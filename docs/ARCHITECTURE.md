# Architecture

## Goals

- Recreate a classic `osk.exe`-style, floating on-screen keyboard for Linux desktops.
  Mouse/trackpad input, not a touchscreen keyboard.
- C++20 and Qt 6 Widgets (no QML), built with CMake. X11 input uses XTEST with the X11
  core keyboard mapping; Wayland input uses the desktop RemoteDesktop portal.
- Distribution packages; Qt is not built from source.
- Backends report what they can and cannot do.

## Components

| Component | Responsibility |
|---|---|
| **UI layer** (`src/ui`) | Renders the keyboard and title/drag bar, handles pointer input, paints key/latch/lock state, and shows capability and limitation messages. Applies window hints through Qt APIs. Includes no X11 or Wayland protocol headers; uses the optional LayerShellQt wrapper for the Wayland overlay. |
| **Keyboard controller** (`src/controller`) | State machine for key press/release, sticky and locked modifiers, Caps Lock and Scroll Lock, and per-key modifier bracketing. Aggregates the logical modifier/lock masks by role so backends never see key ids. No display-server calls. |
| **Layout manager** (`src/layout`) | Loads and validates the data-driven layout (`data/layouts/classic-tkl.json`): geometry, key ids, labels, groups, actions, and optional key roles. When a key omits `role`, the role is inferred from the shipped key ids. No platform headers. |
| **Input backend interface** (`src/backend/interface`) | Platform-neutral types (`BackendCapabilities`, `InjectionResult`, `KeyAction`, `LogicalState`), the `InputBackend` interface, and `BackendEvents` (typed QObject signals for UI status and lock updates). |
| **X11 backend** (`src/backend/x11`) | XTEST injection and keysym-to-keycode mapping. The only module that includes X11/XTEST headers. |
| **Wayland backend** (`src/backend/wayland`) | RemoteDesktop portal session and `NotifyKeyboardKeysym` injection over D-Bus. The only module with portal-specific code. |
| **Settings manager** (`src/settings`) | Persists window position, overlay margins, and the portal restore token through `QSettings`. No display-server headers. |

`CompositeBackend` (`src/backend`) sits inside the backend layer and routes each key
event to the selected backend. Only one backend is active for a given key.

## Backend selection

The mode is `auto` by default and is never saved. `OSK_BACKEND` or
`--backend=` selects a mode for one run.

| Session | `auto` | Explicit `x11` | Explicit `wayland` |
|---|---|---|---|
| Wayland | portal only | XTEST (opt-in) | portal |
| X11 | XTEST | XTEST | portal |

- On Wayland, `auto` does not fall back to X11. X11 injection has to be requested
  explicitly so the portal permission remains the real gate. The status line names the
  active path (for example `Wayland portal` or `X11/XTEST`).
- On X11 there is no portal path, so `auto` uses XTEST.
- If the portal is waiting, denied, or unavailable, no keys are sent in `auto` mode.

## Wayland portal flow

1. `CreateSession`
2. `SelectDevices` with `types=1` (keyboard only) and `persist_mode=1` by default;
   `--portal-persist` requests `persist_mode=2`
3. `Start`
4. `NotifyKeyboardKeysym` for each key symbol

The portal may return a restore token when the desktop allows persistence. It is stored
in the config file and offered on later launches. This implementation does not use libei
or `zwp_virtual_keyboard_v1`; only the portal method is implemented.

## Window behavior

- Qt hints: `Qt::Tool`, `WindowDoesNotAcceptFocus`, `WindowStaysOnTopHint`,
  `WA_ShowWithoutActivating`, `WA_X11DoNotAcceptFocus`.
- On X11, the backend also sets `_NET_WM_WINDOW_TYPE_UTILITY` and requests
  `_NET_WM_STATE_ABOVE` (best-effort, compositor-dependent).
- On Wayland with LayerShellQt available, the window becomes a layer-shell overlay with
  keyboard interactivity set to none, positioned by margins and moved with a drag bar.
  Without LayerShellQt it falls back to a normal Qt window.
- In the tested KDE setup, native Wayland targets received input only with a KWin rule
  for the window class `att-osk` (**Accept focus = Force No**, **Keep above = Force
  Yes**). Without it the window took focus and native targets received no input. Other
  compositors are untested.

## Data flow

```
UI  ->  KeyboardController  ->  CompositeBackend  ->  X11Backend | PortalBackend
         ^            ^
      LayoutModel   SettingsManager
```

UI, controller, layout, and settings contain no display-server headers. X11 and Wayland
protocol headers are limited to the backend modules; the UI additionally uses the
optional LayerShellQt wrapper for the Wayland overlay.

## Directory layout

```text
att-osk/
├─ CMakeLists.txt
├─ AGENTS.md
├─ README.md
├─ LICENSE
├─ docs/
│  ├─ ARCHITECTURE.md
│  ├─ TECHNICAL_DECISIONS.md
│  └─ KNOWN_LIMITATIONS.md
├─ data/layouts/classic-tkl.json
├─ src/
│  ├─ app/          # main() and wiring
│  ├─ ui/           # Qt Widgets UI
│  ├─ controller/   # key state machine
│  ├─ layout/       # layout loading/validation
│  ├─ backend/
│  │  ├─ interface/
│  │  ├─ x11/
│  │  └─ wayland/
│  └─ settings/
├─ tests/
└─ tools/check-requirements.sh
```