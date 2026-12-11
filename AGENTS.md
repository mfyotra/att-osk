# AGENTS.md

## Objective

att-osk is a lightweight, floating on-screen keyboard for Linux desktops, modeled on
the classic Windows On-Screen Keyboard. It uses rectangular keys and palette-derived
colours, with two fixed accents for the modifier states — amber for sticky, green for
locked — so the states stay distinguishable even when a theme's highlight colour is a
single hue; text contrast is chosen automatically. It has a title bar (a drag bar
under layer-shell). It is not a touchscreen keyboard. It lets
you type into other applications with a mouse or trackpad when the physical keyboard is
unavailable.

## Stack

C++20, Qt 6 Widgets (no QML), CMake, GCC. X11 input uses XTEST with the X11 core keyboard
mapping; Wayland input uses the RemoteDesktop portal. The build uses distribution
packages; Qt is not built from source.

This repository uses that stack. Forks can choose another stack. Adding a dependency
needs a prior discussion.

## Architecture

- **UI layer (Qt 6 Widgets):** renders the keyboard, handles pointer input, shows
  key/latch/lock state and capability messages, and applies window hints through Qt APIs.
  It includes no X11 or Wayland protocol headers; it uses the optional LayerShellQt
  wrapper for the Wayland overlay.
- **Keyboard controller:** key state machine, sticky/toggle modifiers, lock handling.
  It makes no display-server calls.
- **Layout manager:** loads and validates the data-driven layout. It includes no
  platform headers.
- **Input backend interface:** capability and injection API with shared types and no
  platform headers.
- **X11 backend:** XTEST injection and key mapping. X11/XTEST headers are limited to
  this module.
- **Wayland backend:** RemoteDesktop portal keyboard injection through D-Bus. Portal
  code is limited to this module. There is no libei or virtual-keyboard protocol path.
- **Settings manager:** window position, margins, and portal token. It
  includes no display-server headers.

Backends are selected at runtime from the session type (`XDG_SESSION_TYPE`,
`WAYLAND_DISPLAY`, `DISPLAY`) and from what the backend can actually do (XTEST
availability, portal availability and authorization).

The UI reports what the active backend can and cannot do. Unsupported behavior is
reported as unsupported, and tested/untested scope is recorded in
`docs/KNOWN_LIMITATIONS.md`.

Design references: `docs/ARCHITECTURE.md`, `docs/TECHNICAL_DECISIONS.md`,
`docs/KNOWN_LIMITATIONS.md`.

## Behavior

- Floating and movable; always-on-top where the desktop allows it.
- Clicking a key does not take focus from the target application when the desktop
  supports it.
- Sticky/toggle modifiers, Shift, Caps Lock, Ctrl and Alt work where the backend and
  desktop allow them. Key state is visible.
- Window position and settings are remembered.
- Fn is firmware-level on most hardware and is not included.

## Safety

- Installing packages, changing system configuration, or using root requires explicit
  approval first.
- The program does not use root, `/dev/uinput`, or other privileged input devices.
- Large dependencies are not downloaded without a reason.
- Pushing or publishing requires explicit approval.

## Working style

- Work in small steps and stop for approval at checkpoints.
- Technical claims are checked against installed headers, protocol files, man pages, or
  official documentation.
- Use documented APIs.
- Record what was tested, where, and how. Untested behavior stays labeled untested.
- Findings are recorded in the existing docs (`README.md`, `docs/`). Working reports
  (audits, handoffs, plans) are temporary: once each finding is fixed or accepted, record
  the conclusion and delete the report. Never leave session notes in the repository.
- Chat replies stay short.
- If budget is low, save progress and stop at a clean checkpoint.

## Engineering conventions

- Geometry comes from runtime screen, window, and widget sizes, then gets clamped.
- Fixes address the root cause instead of working around it.
- Commits use Conventional Commits.

## Code conventions

- Keep the module boundaries described above.
- Naming: types/classes `PascalCase`; functions/variables `camelCase`;
  constants/macros `UPPER_SNAKE_CASE`.
- Use `#pragma once`, RAII, and smart pointers for ownership.
- Keep UI code Qt-idiomatic (signals/slots, Qt parent/ownership).
- Comment non-obvious behavior and capability handling.
- Follow `.clang-format` if one is added.

## Build and test

- Build: `cmake -S . -B build && cmake --build build`
- Tests: `ctest --test-dir build`
