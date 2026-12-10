# Manual desktop checklist

These checks need a real desktop session; the automated suites cannot cover the compositor,
the real portal, or input into other applications. Run once per release, on the sessions
you support. Record pass/fail and the session type.

## Wayland (KDE with the documented KWin rule)

- [ ] Launch from a terminal. The portal prompt appears once; approve it.
- [ ] Type into a text editor through att-osk: letters, Space, Return, Backspace.
- [ ] **Drag the top bar: the window moves live, with the pointer.**
- [ ] **After dragging, type a key: the window must not move or jump.**
- [ ] Shift: click once (sticky/latched), type a letter, it is uppercase.
- [ ] Caps Lock: click to toggle; letters change case; the key shows the locked state.
- [ ] Ctrl then C with text selected copies; Ctrl then V pastes.
- [ ] Arrow keys and Tab move focus in the target app.
- [ ] Deny the portal prompt once; the status says permission is needed. Click the status
      line to retry and approve; typing works.
- [ ] Close and relaunch: record whether the desktop prompts again (session-only grant
      versus a persisted one).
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
- [ ] High-contrast theme: keys and labels remain readable.
- [ ] 200% scaling and a second monitor: the window stays reachable after unplugging the
      monitor it was on.

## Record results

Note the desktop, session type, att-osk commit, and anything that failed. A failure here is
a release blocker for that session type.
