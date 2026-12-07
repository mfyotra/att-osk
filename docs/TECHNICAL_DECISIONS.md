# Technical Decisions

Decisions that shape the current implementation, with the reason and the cost.

## 1. Stack: C++20 + Qt 6 Widgets

**Decision:** C++20, Qt 6 Widgets, CMake, GCC. No QML, no web runtime, no Electron,
Node.js, Rust, or Docker.

**Why:** A small native desktop program with a classic widget look and distribution
packages for Qt 6.

**Cost:** No cross-platform runtime beyond Qt; the UI is desktop-only.

## 2. Module boundaries

**Decision:** UI, keyboard controller, layout manager, input backend interface, X11
backend, Wayland backend, and settings manager. UI, controller, layout, and settings
must not include X11 or Wayland headers.

**Why:** Keeps platform code isolated and makes the behavior testable without a display
server.

**Cost:** A little more wiring than a single-class implementation.

## 3. Wayland default: portal only

**Decision:** On a Wayland session, `auto` selects the portal and never falls back to
X11. X11 is available only with an explicit `OSK_BACKEND=x11` or `--backend=x11`.
On an X11 session, `auto` uses XTEST.

**Why:** XTEST bypasses the desktop's permission prompt. Falling back to it silently
would make the portal grant look like a security boundary when it was not. Explicit
opt-in keeps the choice with the user.

**Cost:** On Wayland, typing into X11/Xwayland windows stops working unless the portal
is authorized or X11 is requested.

## 4. Wayland injection: RemoteDesktop portal, no libei

**Decision:** Use `org.freedesktop.portal.RemoteDesktop` with
`NotifyKeyboardKeysym`. Request the keyboard device only (`types=1`) and
`persist_mode=2`, and store the restore token when the desktop returns one.

**Why:** The portal is the mechanism KDE actually exposes to ordinary clients on the
tested session. It is consent-based and works without root or `/dev/uinput`.

**Cost:** A portal permission is required. There is no per-key consent, and the grant
lasts until revoked or the session closes. libei and `zwp_virtual_keyboard_v1` are not
implemented.

## 5. X11 injection: XTEST, no remapping

**Decision:** Inject through `XTestFakeKeyEvent` with keysym-to-keycode mapping. If a
character is not on the active layout, report it unsupported. Do not temporarily remap
the keyboard.

**Why:** Remapping is racy and changes the user's keyboard for other applications.

**Cost:** Characters outside the active layout cannot be typed.

## 6. Layout: data-driven JSON

**Decision:** Load key geometry, ids, labels, groups, and actions from
`data/layouts/classic-tkl.json`. Validate and fail fast on an invalid file.

**Why:** Layout changes do not require recompiling; geometry is not hard-coded in the UI.

**Cost:** A malformed layout file stops the program with an error instead of guessing.

## 7. Windowing: Qt hints plus layer-shell

**Decision:** Request non-activating, always-on-top behavior with Qt window flags. On
Wayland, use a LayerShellQt overlay with keyboard interactivity disabled when available.
On KDE, document the required KWin rule for native Wayland targets.

**Why:** The keyboard must not take focus from the target application. Layer-shell gives
a stable overlay position without a window manager rule on Wayland.

**Cost:** Layer-shell is compositor-specific. Without LayerShellQt the program falls back
to a normal window and behavior depends on the compositor.

## 8. Settings and privacy

**Decision:** Store settings with `QSettings` in
`${XDG_CONFIG_HOME:-~/.config}/att-osk/att-osk.conf`, and restrict the file to `0600`
and its directory to `0700` after every write.

**Why:** The file can contain a portal restore token. It should not be readable by other
users. It contains no typed text.

**Cost:** The program changes permissions of an existing config file on startup.

## 9. Safety boundaries

**Decision:** No root, `sudo`, `pkexec`, `setuid`, `/dev/uinput`, telemetry, network
clients, clipboard access, screen capture, autostart entries, or system services.

**Why:** The program only needs to inject key events through the session's existing
input path.

**Cost:** Environments where neither XTEST nor the portal is available cannot be
supported.

## 10. Deliberately out of scope

- Fn keys (firmware-level on most hardware).
- Touch and gesture input.
- Characters not present in the active layout.
- Per-key or per-application consent on X11.
- Support claims for compositors, desktops, or screen sizes that were not tested.
