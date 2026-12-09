#include "layout/KeySymbols.h"

namespace osk::layout {

namespace {

struct ActionKeysym {
    const char* name;
    int keysym;
    bool layoutAction;
};

// X11 keysym values from X11/keysymdef.h. This is the single action-name table used by
// layout validation and both input backends.
//   - "Space" is a backend alias that layout validation has never accepted.
//   - "Num_Lock" is accepted by validation but deliberately has no injectable keysym;
//     the shipped layout has no Num Lock key.
constexpr ActionKeysym kActions[] = {
    {"Return", 0xff0d, true},      // XK_Return
    {"BackSpace", 0xff08, true},   // XK_BackSpace
    {"Tab", 0xff09, true},         // XK_Tab
    {"Escape", 0xff1b, true},      // XK_Escape
    {"space", 0x0020, true},       // XK_space
    {"Space", 0x0020, false},      // backend alias only
    {"Shift_L", 0xffe1, true},     // XK_Shift_L
    {"Shift_R", 0xffe2, true},     // XK_Shift_R
    {"Control_L", 0xffe3, true},   // XK_Control_L
    {"Control_R", 0xffe4, true},   // XK_Control_R
    {"Alt_L", 0xffe9, true},       // XK_Alt_L
    {"Alt_R", 0xffea, true},       // XK_Alt_R
    {"Super_L", 0xffeb, true},     // XK_Super_L
    {"Super_R", 0xffec, true},     // XK_Super_R
    {"Caps_Lock", 0xffe5, true},   // XK_Caps_Lock
    {"Num_Lock", 0, true},         // validation-only; no injected mapping
    {"Scroll_Lock", 0xff14, true}, // XK_Scroll_Lock
    {"Menu", 0xff67, true},        // XK_Menu
    {"Print", 0xff61, true},       // XK_Print
    {"Pause", 0xff13, true},       // XK_Pause
    {"F1", 0xffbe, true},          // XK_F1
    {"F2", 0xffbf, true},          // XK_F2
    {"F3", 0xffc0, true},          // XK_F3
    {"F4", 0xffc1, true},          // XK_F4
    {"F5", 0xffc2, true},          // XK_F5
    {"F6", 0xffc3, true},          // XK_F6
    {"F7", 0xffc4, true},          // XK_F7
    {"F8", 0xffc5, true},          // XK_F8
    {"F9", 0xffc6, true},          // XK_F9
    {"F10", 0xffc7, true},         // XK_F10
    {"F11", 0xffc8, true},         // XK_F11
    {"F12", 0xffc9, true},         // XK_F12
    {"Insert", 0xff63, true},      // XK_Insert
    {"Delete", 0xffff, true},      // XK_Delete
    {"Home", 0xff50, true},        // XK_Home
    {"End", 0xff57, true},         // XK_End
    {"Prior", 0xff55, true},       // XK_Prior (Page Up)
    {"Next", 0xff56, true},        // XK_Next (Page Down)
    {"Up", 0xff52, true},          // XK_Up
    {"Down", 0xff54, true},        // XK_Down
    {"Left", 0xff51, true},        // XK_Left
    {"Right", 0xff53, true},       // XK_Right
};

} // namespace

int keysymForAction(const QString& action) {
    for (const auto& entry : kActions) {
        if (action == QLatin1String(entry.name)) return entry.keysym;
    }
    return 0;
}

bool isKnownAction(const QString& action) {
    for (const auto& entry : kActions) {
        if (action == QLatin1String(entry.name)) return entry.layoutAction;
    }
    return false;
}

} // namespace osk::layout
