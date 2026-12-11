# Technical Decisions

Decisions that shape the current implementation, with the reason and the cost. These
describe this tree, not rules for forks.

## 1. Stack: C++20 + Qt 6 Widgets

**Decision:** C++20, Qt 6 Widgets, CMake, GCC. This repository uses that stack; forks
can choose another.

**Why:** A small native desktop program with a classic widget look and distribution
packages for Qt 6.

**Cost:** No cross-platform runtime beyond Qt; the UI is desktop-only.

## 2. Module boundaries

**Decision:** UI, keyboard controller, layout manager, input backend interface, X11
backend, Wayland backend, and settings manager. UI, controller, layout, and settings
include no X11 or Wayland protocol headers. The UI uses the optional LayerShellQt
wrapper for the Wayland overlay.

**Why:** Keeps platform code isolated and makes the behavior testable without a display
server.

**Cost:** A little more wiring than a single-class implementation.

## 3. Wayland default: portal only

**Decision:** On a Wayland session, `auto` selects the portal and does not fall back to
X11. X11 is available with an explicit `OSK_BACKEND=x11` or `--backend=x11`.
On an X11 session, `auto` uses XTEST.

**Why:** XTEST bypasses the desktop's permission prompt. Falling back to it silently
would make the portal grant look like a security boundary when it was not. Explicit
opt-in keeps the choice with the user.

**Cost:** On Wayland, typing into X11/Xwayland windows stops working unless the portal
is authorized or X11 is requested.

## 4. Wayland injection: RemoteDesktop portal, no libei

**Decision:** Use `org.freedesktop.portal.RemoteDesktop` with
`NotifyKeyboardKeysym`. Request the keyboard device only (`types=1`). The default
permission is session-only (`persist_mode=1`); `--portal-persist` requests
`persist_mode=2` and stores the restore token when the desktop returns one.

**Why:** The portal is the mechanism KDE actually exposes to ordinary clients on the
tested session. It is consent-based and works without root or `/dev/uinput`.

**Cost:** A portal permission is required. There is no per-key consent. By default the
grant lasts until att-osk exits; with `--portal-persist` a stored restore token can
carry it across launches. libei and `zwp_virtual_keyboard_v1` are not implemented.

**Lock keys:** Caps Lock is never sent to the compositor. att-osk computes letter case
itself and cannot observe the compositor's Caps state, so a real toggle would fight the
local state. Scroll Lock is sent as a real keysym: it has no case role and applications
use it. Its indicator is a local latch, so a physical toggle cannot update it.

## 5. X11 injection: XTEST, no remapping

**Decision:** Inject through `XTestFakeKeyEvent` with keysym-to-keycode mapping. If a
character is not on the active layout, report it unsupported. The code does not remap
the keyboard.

**Why:** Remapping is racy and changes the user's keyboard for other applications.

**Cost:** Characters outside the active layout cannot be typed.

## 6. Layout: data-driven JSON

**Decision:** Load key geometry, ids, labels, groups, actions, and optional roles from
`data/layouts/classic-tkl.json`. A key's `role` (for example `alt` with action `Alt_R`)
names its logical modifier or lock; when it is omitted, the role is inferred from the
shipped key ids. Validate and fail fast on an invalid file.

**Why:** Layout changes do not require recompiling; geometry is not hard-coded in the UI.

**Cost:** A structurally invalid layout file stops the program with an error instead of
guessing.

## 7. Windowing: Qt hints plus layer-shell

**Decision:** Request non-activating, always-on-top behavior with Qt window flags. On
Wayland, use a LayerShellQt overlay with keyboard interactivity disabled when available.
In the tested KDE setup, native Wayland targets received input only with a KWin rule;
the steps are in `docs/KNOWN_LIMITATIONS.md`.

**Why:** The keyboard is designed not to take focus from the target application.
Layer-shell gives a stable overlay position.

**Cost:** Layer-shell is compositor-specific. Without LayerShellQt the program falls back
to a normal window and behavior depends on the compositor.

## 8. Settings and privacy

**Decision:** Store settings with `QSettings` in
`${XDG_CONFIG_HOME:-~/.config}/att-osk/att-osk.conf`, with the file restricted to `0600`
and its directory to `0700` after every write.

**Why:** The file can contain a portal restore token. It is kept readable only by the
user. It contains no typed text.

**Cost:** The program changes permissions of an existing config file on startup.

## 9. Safety boundaries

**Decision:** The code does not use root, `sudo`, `pkexec`, `setuid`, `/dev/uinput`,
telemetry, network clients, clipboard access, screen capture, autostart entries, or
system services.

**Why:** The program only needs to inject key events through the session's existing
input path.

**Cost:** Environments where neither XTEST nor the portal is available cannot be
supported.

## 10. Out of scope

- Fn keys (firmware-level on most hardware).
- Touch and gesture input.
- Characters not present in the active layout when injecting through X11 (the portal path
  sends a Unicode keysym instead).
- Per-key or per-application consent on X11.
- Support claims for compositors, desktops, or screen sizes that were not tested.
