# att-osk

On-screen keyboard for Linux desktops. Click keys to type into the application that was
focused before you clicked.

![att-osk on-screen keyboard](docs/screenshot.webp)

It is a normal desktop program: not a service, not a daemon, and not a network client. The
exception is an explicitly remote `DISPLAY`: XTEST would then send key events over the
network.

## AI disclosure

This is a vibe-coded personal project: built with an AI coding assistant to solve one
person's problem (typing when the physical keyboard is unavailable), not as a product.
Expect rough edges, and treat anything outside the environment under [Tested](#tested)
as unverified. It has had no professional security or accessibility review.

You are free to fork it, change the layout, and adjust it to your own desktop. If you
need maintained, supported accessibility software, use your desktop's built-in
on-screen keyboard instead.

## Where it fits

Most Linux on-screen keyboards are built for one of two worlds:

- **X11-era desktop tools** (Onboard, xvkbd, matchbox-keyboard, Florence) inject through
  X11 and predate the Wayland desktop.
- **Mobile and compositor keyboards** (Squeekboard, Maliit, wvkbd, the GNOME and Plasma
  built-ins) are input-method components: the compositor decides when and where they
  appear.

att-osk is neither. It is a desktop window separate from the application you are typing
into: clicking a key sends that character to the application that had focus before you
clicked, not to the keyboard window itself. So if the physical keyboard stops working,
the app you already have open keeps the cursor where it was — in an address bar, a
search box, a terminal prompt — and you type into it by clicking keys on att-osk.

It has one input path per session type. On X11 it calls XTEST (`XTestFakeKeyEvent`); on
Wayland it uses the `org.freedesktop.portal.RemoteDesktop` interface and sends keysyms
with `NotifyKeyboardKeysym`. Because that is a normal D-Bus portal call, it needs no
root, `/dev/uinput`, libei, compositor patch or background service.

## What it does on your computer

### What it reads

- Clicks, drags and scrolls on its own window.
- `XDG_SESSION_TYPE`, `WAYLAND_DISPLAY` and `DISPLAY`, to choose an input path.
- The layout file shipped in `data/layouts/` (key ids, labels, geometry).
- The config file (window position, overlay margins, portal token).
- `OSK_BACKEND` and the `OSK_DEBUG_*` variables, when you set them.
- The active X11 keyboard mapping when X11 injection is used, to resolve key symbols.

It does not read other applications' contents, the clipboard, or your input history.
There is no clipboard or screen-capture code in `src/`.

### What it sends

- **Wayland (the default on a Wayland session):** key symbols through the desktop portal
  `org.freedesktop.portal.RemoteDesktop`, method `NotifyKeyboardKeysym`. It requests the
  keyboard device only (`types=1`); it does not request pointer or touchscreen control.
- **X11 session:** key events through the X server's XTEST extension
  (`XTestFakeKeyEvent`), the same mechanism `xdotool` uses.
- **X11 on a Wayland session:** disabled by default. See [X11 opt-in](#x11-opt-in-on-wayland).

It does not read or store the text produced by those key events.

### What it writes

- `${XDG_CONFIG_HOME:-~/.config}/att-osk/att-osk.conf`, permissions `0600`
  (its directory `0700`). It contains only:
  - window position and size,
  - overlay margins,
  - on Wayland, the portal restore token issued by your desktop.

  It does not contain typed text.
- Nothing else. The program creates no log files, and it creates no autostart entry,
  service, or system-wide file. `cmake --install` can add the binary, the layout, a menu
  entry and the icon if you run it.

## Permission prompts: your choice

On Wayland, your desktop may ask whether att-osk may send keyboard input to other
applications. The prompt comes from your desktop's portal, not from att-osk.

- **Grant it:** att-osk can send key events to other applications.
- **Decline it:** att-osk cannot type into other applications, and its status line says so.

Both answers are valid. att-osk requests the keyboard device only. By default it asks for
a grant that lasts until att-osk exits (`persist_mode=1`). With `--portal-persist` it asks
the desktop to remember the grant (`persist_mode=2`) and stores the restore token if your
desktop returns one. Deleting the config file removes att-osk's stored token; revoke the
grant in your desktop's privacy or portal settings as well.

On KDE Plasma 6.8 (the version tested here), a `--portal-persist` request includes a
checkbox, "Allow the application to do this without asking next time", because att-osk
then asks for a persistent grant. Checked, it skips the prompt on later launches;
unchecked, you are asked again next launch. att-osk cannot change that default; the
choice belongs to your desktop. Other portal implementations may word or lay out the
prompt differently; only KDE has been tested here.

On the portal path, the Caps and Scroll Lock indicators are internal to att-osk: the portal
does not report the desktop's lock state. Caps Lock is kept internal and never sent, because
att-osk computes letter case itself. Scroll Lock is sent to the target as a real key, since
it has no case role and applications do use it, so its indicator can drift from the desktop
if something else toggles it.

### X11 opt-in on Wayland

X11 injection is off by default on Wayland because X11 has no per-application input
isolation. You can opt in for one run:

```bash
OSK_BACKEND=x11 ./build/att-osk
# or
./build/att-osk --backend=x11
```

This path uses XTEST and reaches X11/Xwayland windows only. It does not type into native
Wayland windows, and it is not gated by the portal. The status line shows
`Ready to type (X11/XTEST, X11 windows only)`. The Caps and Scroll Lock indicators mirror
the X11 server, including toggles from a physical keyboard.

## Logs and debugging

Off by default. The program itself creates no log files.

- `OSK_DEBUG_BACKEND=1`: session/backend status. It never prints the portal restore token.
- `OSK_DEBUG_KEYS=1`: one line per key with a key id and keysym (for example
  `keysym=0x61`). This can reveal what you typed, so it is useful only while
  troubleshooting.
- `OSK_DEBUG_FOCUS=1`: adds the focus state as seen by Qt. No external process is
  started.
  It does not read window contents.

Output goes to the terminal that launched att-osk. It is not sent anywhere.
`tools/check-requirements.sh` writes its own log under `$XDG_RUNTIME_DIR` with mode `0600`.

## Verify them yourself

These are smoke checks (pattern matches), not a security audit.

```bash
# 1. No network or telemetry code in the application.
grep -rniE 'QNetwork|QtNetwork|curl|http://|https://|telemetry|analytics|sentry' src

# 2. No clipboard or screen-capture APIs.
grep -rniE 'QClipboard|QGuiApplication::clipboard|QApplication::clipboard|QScreenCapture|QScreen::grabWindow|QWidget::grab' src

# 3. No root, privileged device, autostart, or service.
grep -rniE '/dev/uinput|sudo|pkexec|setuid' src
find . -name '*.service' -not -path './build/*'
# The only .desktop file is the application menu entry (no autostart keys in it).
cat data/att-osk.desktop

# 4. What is stored, and with which permissions.
stat -c '%a %n' "${XDG_CONFIG_HOME:-$HOME/.config}/att-osk" \
                "${XDG_CONFIG_HOME:-$HOME/.config}/att-osk/att-osk.conf"
cat "${XDG_CONFIG_HOME:-$HOME/.config}/att-osk/att-osk.conf"

# 5. Runtime network check (advanced).
#    Expect no AF_INET/AF_INET6 connections. AF_UNIX sockets are local:
#    the signal socketpair and the D-Bus session bus.
strace -f -e trace=network ./build/att-osk

# 6. Local behavioural self-check (does not inject a key).
./build/att-osk --self-check
```

On Wayland, `--self-check` uses the same portal permission prompt as a normal run.
Without the grant, the check reports that it cannot inject.

`--self-check` never types into the focused window. To exercise the real injection path
deliberately, use `--self-check-inject` (it types a single key into the focused window).

`--check-layout` loads the layout and prints the resolved path and key count without
opening a window. It is a quick way to check an installed copy.

`tools/check-requirements.sh` runs the build, the tests, a static scan for
network/telemetry, clipboard, privileged-device and autostart patterns, and a runtime
self-check. On Wayland it fails if the default `auto` mode selects X11 instead of the
portal. Set `CHECK_INJECT=1` to have the script run the injecting self-check.

The automated test suite needs no display server and no extra packages:

```bash
ctest --test-dir build --output-on-failure
```

Contributor-only harnesses, needed only for the paths a normal run does not exercise:

- `tools/x11-check.sh`: the real X11 backend on a private, authenticated Xvfb display
  (XTEST key injection, Caps Lock mirroring). Needs `xorg-server-xvfb` and `xorg-xauth`.
  It never uses your current `DISPLAY` and removes the server afterwards.
- `tools/portal-check.sh`: the portal state machine against a mock
  `org.freedesktop.portal.RemoteDesktop` service inside `dbus-run-session`. No real
  portal, no prompt.
- `tools/install-check.sh`: installs to a temporary prefix and runs the installed binary
  from an unrelated directory.
- Layout fuzzing: `-DOSK_BUILD_FUZZERS=ON` with clang (`fuzz_layout -max_total_time=60`).

Checks that no harness can cover (live dragging, the real portal prompt, a screen reader,
high contrast themes, extra monitors) are listed in
[docs/MANUAL_CHECKLIST.md](docs/MANUAL_CHECKLIST.md). `tools/drag-capture.sh` captures the
desktop while you drag and compares frames, so "the keyboard moved" is proven by
screenshots rather than by application logs.

## Limitations and threat model (plain)

- att-osk is not a sandbox or a security boundary. It runs with your user privileges.
- **Wayland:** the portal permission is the gate. While the grant is active, att-osk can
  send key events until you revoke it or it exits (the default `persist_mode=1` closes
  the portal session on exit). With `--portal-persist` (`persist_mode=2`) the grant can
  survive relaunches via the stored restore token. There is no per-key consent.
- **X11** (an X11 session, or the explicit X11 opt-in on Wayland): X11 has no
  per-application input isolation. Other programs connected to the same X server can
  generally observe synthetic key events, including keys typed through att-osk. X11
  mode is only appropriate when you trust the other X11 clients in that session.
- The X11 opt-in on Wayland reaches X11/Xwayland windows only, not native Wayland windows.
- In the tested KDE setup, native Wayland targets received input only with a KWin rule
  (Accept focus = Force No, Keep above = Force Yes); see
  [Known limitations](docs/KNOWN_LIMITATIONS.md).
- Debug key logging can reveal what you typed. It is off by default.
- The portal restore token is stored in the config file to avoid repeated prompts.
  Deleting the file removes att-osk's stored token; revoke the grant in your desktop's
  privacy or portal settings as well.
- A modified or malicious build can do anything your user can. The commands above can
  be used to check a build from this source.
- Only the environment under [Tested](#tested) has been verified. Others are untested;
  the status line is the source of truth for what is active.

## Build

Requires a C++20 compiler, CMake 3.20+, and distribution packages for Qt 6 (Core, Gui,
Widgets, DBus) and, for the default build, X11 and XTest. LayerShellQt is optional for
normal use; without it the Wayland window falls back to a normal Qt window, but
`--self-check` requires it on Wayland. Qt is not built from source.

`-DOSK_WITH_X11=OFF` builds the portal backend only (no X11 packages needed), and
`-DOSK_WITH_LAYERSHELL=OFF` skips LayerShellQt even when it is installed.

```bash
cmake -S . -B build
cmake --build build -j4
```

## Run

```bash
./build/att-osk
```

Only one instance runs at a time; a second launch exits with a message instead of competing
for the portal session and config file.

## Install

```bash
cmake --install build                        # into /usr/local by default
cmake --install build --prefix "$HOME/.local" # or per user
```

This adds the binary, the layout, a desktop-menu entry named `att-osk` and the icon in the
hicolor theme, so the keyboard can be started without a terminal. The menu entry runs the
same binary; it has no autostart key and does not start at login.

## Tested

- CachyOS Linux (Arch-based), KDE Plasma 6.8.4, KWin 6.8.4, Wayland session. This is the
  only environment used for the recorded manual checks; see
  [docs/MANUAL_CHECKLIST.md](docs/MANUAL_CHECKLIST.md).
- `./tools/check-requirements.sh` passes there.
- Dragging on the layer-shell overlay was verified on that session: the protocol trace
  shows `zwlr_layer_surface_v1` requests and screenshots confirm the window moves.
- X11 sessions, other compositors, and other screen sizes are untested. The X11 backend
  is covered by `tools/x11-check.sh` against a virtual display, not by a real X11 desktop.
- A screen reader and high contrast themes have not been tested; check the list in
  [docs/MANUAL_CHECKLIST.md](docs/MANUAL_CHECKLIST.md).

## Design notes

- [Architecture](docs/ARCHITECTURE.md)
- [Technical decisions](docs/TECHNICAL_DECISIONS.md)
- [Known limitations](docs/KNOWN_LIMITATIONS.md)

## License

MIT. See [LICENSE](LICENSE).
