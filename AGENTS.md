# AGENTS.md

## Objective
A lightweight, floating virtual keyboard for Linux desktops that recreates the classic Windows On-Screen Keyboard (osk.exe): traditional rectangular keys, dark grey surface, standard desktop title bar. Not a touchscreen keyboard. Its job is to let users type into other applications with a mouse or trackpad when the physical keyboard is unavailable.

## Stack
C++20, Qt 6 Widgets (no QML), CMake, GCC, X11 XTEST for X11 input, libxkbcommon for key mapping, Wayland virtual keyboard where the compositor supports it and allows it. Use distribution packages only (Arch Linux). Never build Qt from source.

## Forbidden
Electron, Node.js, Rust, Docker, web UI, and any runtime framework not listed above. Do not add a dependency without asking.

## Architecture rules (approved)
- **Components (seven):**
  - **UI layer (Qt 6 Widgets):** renders the keyboard, handles pointer input, shows key/latch/lock states and capability/limitation messages; applies window hints via Qt APIs only. **Must not include any X11 or Wayland header.**
  - **Keyboard controller:** state machine for key actions, sticky/toggle modifiers, lock handling, and coordination between UI, layout, and backend. No direct display-server calls.
  - **Layout manager:** loads/validates data-driven layout (geometry, key ids/labels/groups) and provides backend-neutral key/mapping context. No X11/Wayland headers.
  - **Input backend interface:** abstract capability probe and injection API + shared types (no platform headers); reports truthful capabilities/limitations and injection results.
  - **X11 backend:** X11/XTEST injection and key mapping (X11/XTEST headers allowed only in this module/helpers).
  - **Wayland backend:** portal-mediated RemoteDesktop keyboard injection (`NotifyKeyboardKeysym`) where the desktop supports and the user authorizes it; portal/D-Bus headers allowed only in this module/helpers. No libei or virtual-keyboard protocol path.
  - **Settings manager:** persists/restores window position and settings. No display-server headers.
- **Detection/probing:** backends are chosen at runtime by detecting the display server/session (e.g. `XDG_SESSION_TYPE`, `WAYLAND_DISPLAY`, `DISPLAY`) and probing capabilities (e.g. XTEST availability, Wayland protocol/portal capabilities and authorization as applicable). Select only ready, supported backends for the target scope.
- **Honesty:** if a compositor or environment cannot do something, report it in the UI and in `docs/KNOWN_LIMITATIONS.md`. **Never fake support.** Do not claim compatibility that has not been tested.
- **Design references:** `docs/ARCHITECTURE.md`, `docs/TECHNICAL_DECISIONS.md`, `docs/KNOWN_LIMITATIONS.md`.

## Behavior requirements
Floating, movable, always-on-top where supported. Clicking a key must not steal focus from the target application. Sticky/toggle modifiers, correct Shift and Caps Lock, working Ctrl and Alt combinations where the desktop allows them, visible key state, remembered window position and settings. Fn is firmware-level on most hardware: include it only if it can really be injected.

## Safety rules
Ask before installing packages, changing system configuration, or running anything privileged. Do not use root or /dev/uinput without first explaining the security implications and getting approval. Do not download large dependencies unnecessarily.

## Working rules
Work in phases and stop at each checkpoint for approval. Verify technical claims against installed headers, protocol XML files, man pages or current official documentation. Do not invent APIs. Do not claim compatibility that has not been tested; record what was tested, where, and how. Save findings to files as you go. Keep chat replies short and put detail in the files. If you suspect you are running low on budget, save progress and stop at a clean checkpoint.

## Non-negotiable engineering rules
- No hardcoded device/screen-specific values (no fixed monitor sizes/resolutions like 1920x1080, no device-specific coordinates as "the" position). Compute from real runtime geometry (screen/window/widget sizes) and clamp safely.
- No bandaid fixes. Fix root cause.
- Push/publish only with explicit user approval.
- Use Conventional Commits for commits.

## Conventions and commands
- **Coding conventions (C++20 / Qt 6 Widgets):**
  - Keep module boundaries per approved architecture (no X11/Wayland headers in UI, controller, layout, or settings).
  - Use clear, consistent naming: types/classes `PascalCase`; functions/methods/variables `camelCase`; constants/macros `UPPER_SNAKE_CASE` where appropriate.
  - Prefer `#pragma once` for headers. Prefer RAII and smart pointers for ownership; avoid raw owning pointers.
  - Keep UI code Qt-idiomatic (signals/slots, Qt parent/ownership where appropriate).
  - Comment non-obvious behavior and capability/limitation handling. Do not invent APIs or fake capabilities.
  - If a project formatting configuration (e.g. `.clang-format`) is added during implementation, follow it.
- **Final build and test commands:**
  - Build: `cmake -S . -B build && cmake --build build`
  - Tests: `ctest --test-dir build`

## Every phase needs
Written acceptance criteria, and a verification step that was actually run.
