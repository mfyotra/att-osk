# Known Limitations

What has been tested, what has not, and what is not supported. Only the environment
below is verified. Anything not listed as tested is not verified.

**Tested environment:** CachyOS Linux (Arch-based), KDE Plasma 6.8.4, KWin 6.8.4,
Wayland session, 1920x1080, plus a 1366x768 panel for the two-output checks. This is the
only environment used for the recorded checks; see [MANUAL_CHECKLIST.md](MANUAL_CHECKLIST.md).

## Works in the tested environment

- **X11 and Xwayland targets through XTEST:** typing letters, Shift, Caps Lock, Ctrl and
  Alt combinations, navigation keys, focus preservation, and always-on-top.
- **Native Wayland targets through the portal (with the KDE rule below):** letters,
  Shift, Caps Lock, Ctrl+C, Ctrl+V, arrow keys, and F1–F12. Lock indicators are
  app-internal because the portal does not report server lock state. Caps Lock is never
  sent to the compositor; Scroll Lock is sent as a real key, so its indicator is a local
  latch that a physical toggle cannot update.
- **Wayland window:** layer-shell overlay stays above, takes no keyboard focus, and is
  moved with the drag bar.
- **Multi-output, layer-shell:** disabling or unplugging the output the keyboard is on
  dismisses the surface; att-osk stays running, creates a new layer surface on the primary
  remaining output with clamped margins, and stays there when the output returns.
  Changing the mode of its output re-clamps the margins. Verified with the two outputs
  above using `WAYLAND_DEBUG` (a new `zwlr_layer_surface_v1` and `set_margin` on the
  remaining output) and full-screen screenshots.
- **Persistence:** with `--portal-persist`, a portal restore token returned by KDE is
  stored and accepted on the next launch. `att-osk.conf` is `0600`, its directory `0700`.
- **Build and checks:** `ctest` passes (8/8: layout loading/validation and random valid
  layouts, offscreen rendering, press/release routing, controller state, settings
  persistence/permissions, saved-geometry clamping, backend mode selection, and a
  non-injecting self-check with a fake backend). Opt-in harnesses cover the portal state
  machine against a mock service, the real X11 backend under Xvfb, and an installed copy
  run from an unrelated directory. `tools/check-requirements.sh` passes with the portal
  grant active.

## KDE setup used in testing

In the tested setup, native Wayland targets received input only with a KWin Window Rule
for the window class `att-osk`:

- **Accept focus** = **Force No**
- **Keep above** = **Force Yes**

Without the rule, the keyboard window took focus when clicked and native Wayland
applications received no input. The rule lives in the user's KDE settings, not in this
repository.

The rule is added in System Settings → Window Management → Window Rules: add a rule for
window class `att-osk`, set the two values above, then apply. It can be disabled or
removed in the same place.

When att-osk is run from the build tree without an installed desktop entry, KDE names the
portal prompt after the parent application instead of att-osk. Install the desktop entry
(`data/att-osk.desktop`) for the correct name; the grant itself still applies to the
att-osk process.

## Untested

- Plain X11 sessions (no Wayland) and the portal path there.
- X11 lock-state mirroring: exercised against a private Xvfb display (XTEST injection and
  an external lock toggle), but not on a live X11/Xwayland desktop session.
- Compositors and desktops other than KWin, and other portal implementations.
- Screen sizes and scaling other than the tested setup.
- Layer-surface dismissals the compositor sends for reasons other than the pinned output
  disappearing: the window stays open (`closeOnDismissed` is disabled), but no remap is
  attempted until an output changes.
- F1–F12 through the X11 path.
- Ctrl/Alt/Super combinations beyond those listed above.
- Alt+Tab, Alt+F4, Print Screen, Scroll Lock, Pause, and Menu.
- IME and text-input composition.
- Layer-shell behavior without LayerShellQt.
- Screen readers and other assistive technology. Keys expose an accessible name,
  description, button role and latch/lock state, but this has been accepted as untested:
  it has not been verified with Orca or any other screen reader. AT-SPI activation was
  exercised as a proxy and is a zero-hold press; on the real portal it lost some taps and
  ignored two releases (the key auto-repeated until the next key), while real mouse clicks
  were reliable. Treat screen-reader activation as unsupported until it can be tested with
  a real screen reader.
- High-contrast desktop themes. Keys and the legend are drawn from the current palette
  and text contrast is chosen automatically, but this has been accepted as untested: only
  the default offscreen palette was exercised. Sticky and locked modifiers use fixed
  accents blended into the palette background; in a monochrome high-contrast theme they
  still read apart because sticky has a dashed border, locked a thick solid one, and the
  legend bar names the active states in text.

## Not supported

- **Fn key.** Firmware-level on most hardware.
- **Characters not on the active layout on X11.** Reported unsupported: the backend maps
  the symbol through the active X11 keyboard mapping and does not remap the keyboard. On
  the portal path a character is sent as an X11 Unicode keysym instead, so it does not have
  to exist in the compositor's layout. Only the mock portal has exercised that path; what a
  real compositor does with an off-layout character is unverified.
- **Touch and gestures.** Mouse and trackpad only.
- **Per-key or per-application consent.** By default the portal grant lasts until att-osk
  exits; with `--portal-persist`, a stored restore token can carry it across launches.

## If the process dies while a key is held

- `SIGINT`, `SIGTERM` and closing the window take the clean path: held keys, bracketed
  modifiers and the portal session are released.
- A hard kill (`SIGKILL`, OOM kill) or a crash cannot be caught. On X11 the injected key or
  bracketed modifier stays logically down at the X server, because XTEST has no "release
  this client's keys when it disconnects" behaviour. Clear it by pressing that key on a
  physical keyboard, or restart the X session. There is no in-app recovery: one would need
  a helper process or a privileged input device, which this project does not use.
- On the portal path the session ends with the D-Bus connection. Whether a compositor then
  releases the held keys has not been verified.

## Security notes

- att-osk is not a sandbox. It runs with your user privileges, and a modified build can
  do anything your user can.
- On X11, any client connected to the same X server can generally observe synthetic key
  events. X11 has no per-application input isolation.
- `OSK_DEBUG_KEYS=1` prints each key's keysym to the terminal and can reveal what you
  typed. It is off by default.
- The portal restore token is stored in the config file. Deleting the file removes
  att-osk's stored token; revoke the grant in your desktop's privacy or portal settings
  as well.
