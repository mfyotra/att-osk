# AGENTS.md

## Objective

att-osk is a lightweight, floating on-screen keyboard for Linux desktops, modeled on the
classic Windows On-Screen Keyboard. It is a normal desktop window, not a touchscreen
keyboard or input-method component: clicking a key injects input into the application
that had focus before the click.

## Stack and build

C++20, Qt 6 Widgets (no QML), CMake 3.20+, GCC, distribution packages (Qt is not built
from source). Adding a dependency needs prior discussion. The only runtime dependencies
are Qt 6 Core/Gui/Widgets/DBus, X11/XTest when enabled, and optional LayerShellQt.

```bash
cmake -S . -B build
cmake --build build -j4
```

CMake options: `OSK_WITH_X11=OFF` (portal-only, no X11 packages),
`OSK_WITH_LAYERSHELL=OFF`, `OSK_SANITIZE=ON` (ASan+UBSan),
`OSK_BUILD_FUZZERS=ON` (clang/libFuzzer). Warnings are `-Wall -Wextra -Wpedantic -Wshadow`;
keep the tree warning-free. `.clang-format` exists (LLVM baseline, 4 spaces, 100
columns); apply it gradually and never reformat unrelated code in a change.

## Architecture

Entrypoint is `src/app/main.cpp` (CLI options, layout lookup, single-instance lock,
backend construction, window). Data flow:
`UI -> KeyboardController -> CompositeBackend -> X11Backend | PortalBackend`.

- `src/ui/` — Qt Widgets rendering, pointer/drag handling, state and status display.
- `src/controller/` — key state machine, sticky/toggle modifiers, Caps/Scroll Lock, and
  modifier bracketing; no display-server calls.
- `src/layout/` — loads/validates `data/layouts/classic-tkl.json` and resolves
  keysyms/keycodes. Layout is data-driven; a key's `role` may be inferred from its id.
- `src/backend/interface/` — platform-neutral types, `InputBackend`, backend events.
- `src/backend/ModePolicy.*` and `CompositeBackend.*` — backend selection/routing.
- `src/backend/x11/` — the only place X11/XTEST headers are allowed.
- `src/backend/wayland/` — the only place portal/D-Bus backend code is allowed.
- `src/settings/` — `QSettings` config (position, overlay margins, portal token) at
  `${XDG_CONFIG_HOME:-~/.config}/att-osk/att-osk.conf`, forced to 0600 (dir 0700).

Keep modules and CMake targets matching these boundaries (`osk_backend_interface`,
`osk_layout`, `osk_controller`, `osk_settings`, `osk_backend_x11`,
`osk_backend_portal`, `osk_ui`, `att-osk`). Do not leak X11 or Wayland protocol headers
into UI, controller, layout, or settings.

Backend selection: `auto` uses the RemoteDesktop portal on Wayland and XTEST on X11;
on Wayland it **never** falls back to X11. X11 on Wayland requires explicit
`OSK_BACKEND=x11` or `--backend=x11`. Portal path uses
`org.freedesktop.portal.RemoteDesktop` with `NotifyKeyboardKeysym`; no libei or
virtual-keyboard protocol. Caps Lock is never sent on the portal path (case is computed
locally); Scroll Lock is. Layout path lookup tries the compiled install dir then source
`data/` dir; there is no cwd/relative fallback.

Design references: `docs/ARCHITECTURE.md`, `docs/TECHNICAL_DECISIONS.md`,
`docs/KNOWN_LIMITATIONS.md`. Only CachyOS/KDE Plasma 6.8 Wayland is tested; record
tested vs untested honestly and keep claims aligned with `docs/KNOWN_LIMITATIONS.md`.

## Tests and checks

Headless tests (8, no display server needed) match CI:

```bash
QT_QPA_PLATFORM=offscreen ctest --test-dir build --output-on-failure
QT_QPA_PLATFORM=offscreen ctest --test-dir build -R layout --output-on-failure  # one test
```

Test names: `layout`, `rendering`, `backend`, `controller`, `settings`, `selfcheck`,
`modepolicy`, `randomlayouts`. `test_portal` and `test_x11` are compiled but deliberately
not registered with ctest; run them via their harnesses:

```bash
./tools/portal-check.sh   # needs dbus-run-session, python3; uses mock portal, no prompt
./tools/x11-check.sh      # needs Xvfb, xauth, mcookie, xdpyinfo; private display
./tools/install-check.sh  # temp prefix install + runs installed binary from elsewhere
```

`tools/check-requirements.sh` runs build + ctest + grep-based privacy/safety guards
(no network/telemetry APIs, clipboard, sudo/uinput, autostart, legacy names) + runtime
`--self-check`; needs `rg`. It writes a private log under `$XDG_RUNTIME_DIR`, and on a
Wayland session it needs an active portal grant. `CHECK_INJECT=1` makes it type one key
into the focused window; do not set it casually.

Manual smoke commands: `./build/att-osk --check-layout` (no window/backend) and
`./build/att-osk --self-check` (does not inject). `--self-check-inject` types a key.
Fuzzing: configure with `-DOSK_BUILD_FUZZERS=ON` using clang, then
`./build/fuzz_layout -max_total_time=60`.

For sanitizer runs, CI sets `ASAN_OPTIONS=detect_leaks=0` (third-party Qt/X11 exit
allocations) and `UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1`.

## Conventions and constraints

- Naming: types/classes `PascalCase`; functions/variables `camelCase`; macros/constants
  `UPPER_SNAKE_CASE`. Use `#pragma once`, RAII, smart pointers for ownership, and
  Qt-idiomatic signals/slots and parent ownership in UI code.
- Geometry comes from runtime screen/window/widget sizes, then gets clamped; don't
  hard-code sizes.
- Fix root causes, not symptoms. Keep changes minimal and scoped.
- Safety boundary enforced by the check script and docs: no network/telemetry code,
  clipboard/screen capture, root/`sudo`/`pkexec`/`setuid`, `/dev/uinput`, autostart, or
  services. Installing packages, changing system config, using root, adding large
  dependencies, or pushing/publishing needs explicit approval first.
- Work in small steps and stop at approval checkpoints. Chat replies stay short.
- Record what was tested, where, and how. Findings belong in `README.md`/`docs/`;
  working audits/plans/handoffs are temporary and must be deleted once resolved — never
  commit session notes.
- Commits use Conventional Commits.
- Layer-shell windows: role must be installed before show, never from `showEvent`;
  verify with `WAYLAND_DEBUG=1` (`zwlr_layer_surface_v1`) and screenshots, not just logs.
