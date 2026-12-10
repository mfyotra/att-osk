#pragma once

#include <QString>

namespace osk::layout {

// The layout fields a character key needs to be resolved. Plain values so the layout
// module does not include the backend interface (which passes these along per event).
struct CharKeyInput {
    QString keyId;
    QString label;
    QString symbol;
    QString secondaryLabel;
    QString action;
};

struct CharResolution {
    bool valid = false;
    bool unsupported = false; // the key exists, but its symbol cannot be injected
    unsigned int keysym = 0;  // X11 keysym value
    QString text;             // symbol chosen for injection (diagnostics)
    QString reason;           // set when valid is false
};

// Chooses the symbol a kind:"char" key types, given the logical Shift/Caps state, and
// converts it to an X11 keysym. Letters use Shift XOR Caps; keys with a secondary label
// use it while Shift is active; Caps alone does not affect non-letters. No platform
// headers: X11 still maps the keysym to a keycode and Wayland passes it to
// NotifyKeyboardKeysym.
CharResolution resolveCharKeysym(const CharKeyInput& key, bool shiftActive, bool capsLockActive);

} // namespace osk::layout
