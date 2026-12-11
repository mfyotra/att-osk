# Manual desktop checklist

Real-session checks that the automated suites cannot cover. Run once per release on the
sessions you support. Record pass, fail, or not tested. Anything not run stays untested.

## Status

Environment used for the recorded run:

- CachyOS Linux (Arch-based), KDE Plasma 6.8.4, KWin 6.8.4, Wayland session.
- Two outputs: HDMI-A-1 1920x1080 (primary) and eDP-1 1366x768.

| Area | Status |
|---|---|
| Wayland, KDE Plasma 6.8.4 (this machine) | tested |
| X11 desktop session | not tested |
| Other compositors (GNOME, Sway) | not tested |
| Screen reader (Orca) | not tested |
| High contrast themes | not tested |
| Other screen sizes and scaling | not tested |
| Extra monitors, layer-shell output removal and resize | tested |

## Wayland (KDE with the documented KWin rule)

- [x] Launch from a terminal. The portal prompt appears once; approve it.
- [x] Type into a text editor through att-osk: letters, Space, Return, Backspace.
- [x] Drag the top bar: the window moves live, with the pointer.
- [x] After dragging, type a key: the window does not move or jump.
- [ ] Shift: click once (sticky/latched), type a letter, it is uppercase.
- [ ] Caps Lock: click to toggle; letters change case; the key shows the locked state.
- [ ] Ctrl then C with text selected copies; Ctrl then V pastes.
- [ ] Arrow keys and Tab move focus in the target app.
- [ ] Deny the portal prompt once; the status says permission is needed. Click the status
      line to retry and approve; typing works.
- [ ] Close and relaunch: record whether the desktop prompts again.
- [ ] Revoke the grant in desktop settings while running; att-osk reports it and stops
      typing.

## X11 (a real X11 session, not Xvfb)

- [ ] Launch. Typing works without a prompt.
- [ ] Drag the window; it moves live and does not jump on the next key.
- [ ] Caps Lock toggled from a physical keyboard updates the att-osk key state.
- [ ] Ctrl/Alt combinations, arrows, F1-F12.

## Accessibility

- [ ] With Orca running, every key is announced with a name; modifier keys report
      pressed/checked state.
- [ ] High contrast theme: keys and labels remain readable.
- [ ] 200% scaling: the window stays reachable.
- [x] Two monitors, unplug or disable the one the keyboard is on: it reappears on a
      remaining output and stays there when the output returns. With the second output
      attached, changing its mode keeps the keyboard reachable. Verified with
      `WAYLAND_DEBUG` (new layer surface and clamped margins) and screenshots.

## Record results

Note the desktop, session type, att-osk commit, and anything that failed. A failure here is
a release blocker for that session type.
