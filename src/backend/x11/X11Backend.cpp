#include "backend/x11/X11Backend.h"

#include <X11/Xlib.h>
#include <X11/Xatom.h>
#include <X11/Xutil.h>
#include <X11/keysym.h>
#include <X11/extensions/XTest.h>
#include <X11/XKBlib.h>

#include <QSocketNotifier>

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace osk::backend::x11 {

namespace {

bool debugKeysEnabled() {
    static const bool enabled = qEnvironmentVariableIntValue("OSK_DEBUG_KEYS") == 1;
    return enabled;
}

unsigned long keysymForAction(const QString& action) {
    const QByteArray a = action.toLatin1();
    if (a == "Return") return XK_Return;
    if (a == "BackSpace") return XK_BackSpace;
    if (a == "Tab") return XK_Tab;
    if (a == "Escape") return XK_Escape;
    if (a == "space" || a == "Space") return XK_space;
    if (a == "Shift_L") return XK_Shift_L;
    if (a == "Shift_R") return XK_Shift_R;
    if (a == "Control_L") return XK_Control_L;
    if (a == "Control_R") return XK_Control_R;
    if (a == "Alt_L") return XK_Alt_L;
    if (a == "Alt_R") return XK_Alt_R;
    if (a == "Super_L") return XK_Super_L;
    if (a == "Super_R") return XK_Super_R;
    if (a == "Caps_Lock") return XK_Caps_Lock;
    if (a == "Menu") return XK_Menu;
    if (a == "Print") return XK_Print;
    if (a == "Scroll_Lock") return XK_Scroll_Lock;
    if (a == "Pause") return XK_Pause;
    if (a == "F1") return XK_F1;
    if (a == "F2") return XK_F2;
    if (a == "F3") return XK_F3;
    if (a == "F4") return XK_F4;
    if (a == "F5") return XK_F5;
    if (a == "F6") return XK_F6;
    if (a == "F7") return XK_F7;
    if (a == "F8") return XK_F8;
    if (a == "F9") return XK_F9;
    if (a == "F10") return XK_F10;
    if (a == "F11") return XK_F11;
    if (a == "F12") return XK_F12;
    // Not in part A scope (combos/nav injection), but harmless mapping
    if (a == "Insert") return XK_Insert;
    if (a == "Delete") return XK_Delete;
    if (a == "Home") return XK_Home;
    if (a == "End") return XK_End;
    if (a == "Prior") return XK_Prior;
    if (a == "Next") return XK_Next;
    if (a == "Up") return XK_Up;
    if (a == "Down") return XK_Down;
    if (a == "Left") return XK_Left;
    if (a == "Right") return XK_Right;
    return NoSymbol;
}

bool isLetterLabel(const QString& label) {
    return label.size() == 1 && label.at(0).isLetter() && label.at(0).unicode() >= 'A' && label.at(0).unicode() <= 'Z';
}

const char* pressReleaseStr(bool press) { return press ? "press" : "release"; }

int x11ErrorHandler(Display*, XErrorEvent* event) {
    std::fprintf(stderr, "[X11Backend] X protocol error: request=%d error_code=%d\n",
                 event ? int(event->request_code) : -1, event ? int(event->error_code) : -1);
    std::fflush(stderr);
    return 0; // Ignore: hints and injection must not terminate the process on a stale window.
}

int x11IoErrorHandler(Display*) {
    // Xlib requires that this handler not return. Log and exit deterministically instead of
    // letting the default handler do it without context. In portal mode no X connection is
    // opened at all, so this path only applies when X11 injection is the active backend.
    std::fprintf(stderr, "[X11Backend] X11 connection lost; shutting down.\n");
    std::fflush(stderr);
    std::_Exit(1);
}

} // namespace

X11Backend::X11Backend(QObject* parent) : QObject(parent) {}

X11Backend::~X11Backend() {
    // Safety net: release any modifier keys we may still be holding/injecting.
    releaseAllModifiers();
    closeDisplay();
}

bool X11Backend::openDisplay() {
    if (m_display) return true;
    // Install once per process: a protocol error (for example a stale window id) must not kill
    // the keyboard, and a lost connection exits with a clear message.
    XSetErrorHandler(x11ErrorHandler);
    XSetIOErrorHandler(x11IoErrorHandler);
    m_display = XOpenDisplay(nullptr); // uses DISPLAY env
    if (!m_display) return false;
    m_screen = DefaultScreen(m_display);
    return true;
}

void X11Backend::closeDisplay() {
    teardownLockStateWatch();
    if (m_display) {
        XCloseDisplay(m_display);
        m_display = nullptr;
    }
}

bool X11Backend::setupLockStateWatch() {
    if (!m_display) return false;
    int opcode = 0;
    int eventBase = 0;
    int errorBase = 0;
    if (!XkbQueryExtension(m_display, &opcode, &eventBase, &errorBase, nullptr, nullptr)) return false;
    m_xkbEventBase = eventBase;
    // Ask the server to deliver lock-modifier changes on this connection, including changes made
    // by a physical keyboard. The UI then mirrors the real state instead of guessing.
    XkbSelectEvents(m_display, XkbUseCoreKbd, XkbStateNotifyMask, XkbStateNotifyMask);
    if (!m_stateNotifier) {
        m_stateNotifier = new QSocketNotifier(ConnectionNumber(m_display), QSocketNotifier::Read, this);
        connect(m_stateNotifier, &QSocketNotifier::activated, this, &X11Backend::processXEvents);
    }
    return true;
}

void X11Backend::teardownLockStateWatch() {
    delete m_stateNotifier;
    m_stateNotifier = nullptr;
    m_xkbEventBase = -1;
}

void X11Backend::processXEvents() {
    if (!m_display || m_xkbEventBase < 0) return;
    bool lockChanged = false;
    while (XPending(m_display) > 0) {
        XEvent ev;
        XNextEvent(m_display, &ev);
        if (ev.type == m_xkbEventBase) {
            const auto* xkbEv = reinterpret_cast<const XkbEvent*>(&ev);
            if (xkbEv->any.xkb_type == XkbStateNotify) lockChanged = true;
        }
    }
    if (lockChanged) emit lockStatesChanged();
}

bool X11Backend::queryLockState(const QString& action, bool* active) {
    if (!m_display || !active) return false;
    const KeySym keysym = XStringToKeysym(action.toLatin1().constData());
    if (keysym == NoSymbol) return false;
    XkbStateRec state;
    if (XkbGetState(m_display, XkbUseCoreKbd, &state) != Success) return false;
    // Ask the active keymap which modifier this lock key toggles (Caps -> Lock, Scroll -> Mod3
    // on most layouts). A keymap without a modifier for this keysym cannot be mirrored.
    const unsigned int mask = XkbKeysymToModifiers(m_display, keysym);
    if (mask == 0) return false;
    *active = (state.locked_mods & mask) != 0;
    return true;
}

BackendCapabilities X11Backend::probe() {
    m_caps = BackendCapabilities{};
    m_caps.backendName = QStringLiteral("X11/XTEST");

    if (!openDisplay()) {
        m_caps.canInject = false;
        m_caps.statusMessage = QStringLiteral("Cannot open X11 display (DISPLAY). XTEST injection unavailable.");
        m_caps.limitations << QStringLiteral("No X11 display connection");
        return m_caps;
    }

    const char* dname = DisplayString(m_display);
    m_caps.limitations << QStringLiteral("Connected to X11 display: %1").arg(dname ? QString::fromUtf8(dname) : QStringLiteral("(unknown)"));

    // Runtime XTest probe (required)
    Bool hasXTest = XTestQueryExtension(m_display, &m_xtestEventBase, &m_xtestErrorBase, &m_xtestMajor, &m_xtestMinor);
    if (!hasXTest) {
        m_caps.canInject = false;
        m_caps.statusMessage = QStringLiteral("XTest extension not available on this X server. Injection unavailable.");
        m_caps.limitations << QStringLiteral("XTestQueryExtension returned false");
        return m_caps;
    }

    m_caps.canCheckActiveLayout = false; // symbol presence uses X11 core mapping
    m_caps.supportsFocusPreservationHint = true; // best-effort via Qt/X11 hints; actual behavior must be observed

    // Watch server lock state so the UI can mirror Caps/Scroll Lock instead of guessing.
    setupLockStateWatch();

    m_caps.canInject = true;
    m_caps.statusMessage = QStringLiteral("X11/XTEST ready (XTest %1.%2). Key injection available for X11/Xwayland targets.")
                              .arg(m_xtestMajor).arg(m_xtestMinor);
    m_caps.limitations << QStringLiteral("Active-layout checks use the X11 core keyboard mapping.");
    m_caps.limitations << QStringLiteral("Focus preservation/always-on-top are best-effort and compositor/WM-dependent (must be observed).");
    m_caps.limitations << QStringLiteral("Characters not on active layout are reported unsupported (no remapping).");

    // Diagnostic: log keycodes for common modifiers in active mapping (evidence for Shift_L etc.)
    const unsigned int shiftL = keysymToKeycode(XK_Shift_L);
    const unsigned int shiftR = keysymToKeycode(XK_Shift_R);
    const unsigned int ctrlL = keysymToKeycode(XK_Control_L);
    const unsigned int altL = keysymToKeycode(XK_Alt_L);
    const unsigned int superL = keysymToKeycode(XK_Super_L);
    if (debugKeysEnabled()) {
        std::fprintf(stderr, "[X11Backend] probe: Shift_L keycode=%u Shift_R keycode=%u Control_L=%u Alt_L=%u Super_L=%u\n",
                     shiftL, shiftR, ctrlL, altL, superL);
        std::fflush(stderr);
    }

    return m_caps;
}

void X11Backend::applyWindowHints(uintptr_t nativeWindowId) {
    if (!m_display || nativeWindowId == 0) return;
    const Window w = static_cast<Window>(nativeWindowId);

    // Attempt 1 (part A): Qt flags/attributes set in UI; here apply X11 hints on the keyboard window only.
    // WM_HINTS: InputHint = False (do not request focus/input) - best-effort.
    XWMHints wmHints;
    std::memset(&wmHints, 0, sizeof(wmHints));
    wmHints.flags = InputHint;
    wmHints.input = False;
    XSetWMHints(m_display, w, &wmHints);

    // _NET_WM_WINDOW_TYPE = _NET_WM_WINDOW_TYPE_UTILITY (tool/utility-style window) - requested.
    Atom netWmWindowType = XInternAtom(m_display, "_NET_WM_WINDOW_TYPE", False);
    Atom netWmWindowTypeUtility = XInternAtom(m_display, "_NET_WM_WINDOW_TYPE_UTILITY", False);
    if (netWmWindowType != None && netWmWindowTypeUtility != None) {
        XChangeProperty(m_display, w, netWmWindowType, XA_ATOM, 32, PropModeReplace,
                        reinterpret_cast<unsigned char*>(&netWmWindowTypeUtility), 1);
    }

    // _NET_WM_STATE: request _NET_WM_STATE_ABOVE (always-on-top) - best-effort, compositor-dependent.
    Atom netWmState = XInternAtom(m_display, "_NET_WM_STATE", False);
    Atom netWmStateAbove = XInternAtom(m_display, "_NET_WM_STATE_ABOVE", False);
    if (netWmState != None && netWmStateAbove != None) {
        XChangeProperty(m_display, w, netWmState, XA_ATOM, 32, PropModeReplace,
                        reinterpret_cast<unsigned char*>(&netWmStateAbove), 1);
    }

    XFlush(m_display);
}

unsigned int X11Backend::keysymToKeycode(unsigned long keysym) const {
    if (!m_display || keysym == NoSymbol) return 0;
    return XKeysymToKeycode(m_display, static_cast<KeySym>(keysym));
}

bool X11Backend::hasCurrentKeysym(unsigned int keycode, unsigned long keysym) const {
    if (!m_display || keycode == 0 || keysym == NoSymbol) return false;
    // Fallback: inspect X keymap table for this keycode (active server mapping)
    int keysymsPerKeycode = 0;
    KeySym* map = XGetKeyboardMapping(m_display, static_cast<KeyCode>(keycode), 1, &keysymsPerKeycode);
    if (!map) return false;
    bool found = false;
    for (int i = 0; i < keysymsPerKeycode; ++i) {
        if (static_cast<unsigned long>(map[i]) == keysym) { found = true; break; }
    }
    XFree(map);
    return found;
}

bool X11Backend::isStickyModifierAction(const QString& action) const {
    // Sticky/toggle modifiers handled by UI state (latched/locked): must not be injected as immediate taps.
    // Bracketing is applied around subsequent target keys instead.
    return action == QLatin1String("Shift_L") || action == QLatin1String("Shift_R") ||
           action == QLatin1String("Control_L") || action == QLatin1String("Control_R") ||
           action == QLatin1String("Alt_L") || action == QLatin1String("Alt_R") ||
           action == QLatin1String("Super_L") || action == QLatin1String("Super_R");
}

X11Backend::Mapping X11Backend::resolveKey(const KeyAction& key) const {
    Mapping m;
    if (!m_display || !m_caps.canInject) {
        m.reason = QStringLiteral("Backend not ready");
        return m;
    }

    // Modifiers and locks by action name
    if (key.kind == QStringLiteral("modifier") || key.kind == QStringLiteral("lock")) {
        const unsigned long ks = keysymForAction(key.action);
        if (ks == NoSymbol) {
            m.unsupported = true;
            m.reason = QStringLiteral("Unsupported modifier/lock action: %1").arg(key.action);
            return m;
        }
        const unsigned int kc = keysymToKeycode(ks);
        if (kc == 0) {
            m.unsupported = true;
            m.reason = QStringLiteral("No keycode for %1 on active server mapping").arg(key.action);
            return m;
        }
        m.valid = true;
        m.keycode = kc;
        m.keysym = ks;
        const bool isSticky = (ks == XK_Shift_L || ks == XK_Shift_R ||
                               ks == XK_Control_L || ks == XK_Control_R ||
                               ks == XK_Alt_L || ks == XK_Alt_R ||
                               ks == XK_Super_L || ks == XK_Super_R);
        m.isModifierKey = isSticky; // sticky modifier key (no tap injection)
        m.isLockKey = (ks == XK_Caps_Lock || ks == XK_Scroll_Lock || ks == XK_Num_Lock);
        // Note: if some other lock-like key appears, treat non-sticky lock as tap-capable.
        if (!isSticky && key.kind == QStringLiteral("lock")) m.isLockKey = true;
        return m;
    }

    // Actions and navigation keys (Enter, Backspace, Tab, Esc, arrows, Insert/Home/End/PgUp/PgDn/Delete, PrtSc/Pause/Menu, etc.)
    if (key.kind == QStringLiteral("action") || key.kind == QStringLiteral("navigation")) {
        const unsigned long ks = keysymForAction(key.action);
        if (ks == NoSymbol) {
            m.unsupported = true;
            m.reason = QStringLiteral("Action/navigation not supported: %1").arg(key.action);
            return m;
        }
        const unsigned int kc = keysymToKeycode(ks);
        if (kc == 0) {
            m.unsupported = true;
            m.reason = QStringLiteral("No keycode for action %1 on active server mapping").arg(key.action);
            return m;
        }
        m.valid = true;
        m.keycode = kc;
        m.keysym = ks;
        return m;
    }

    // Characters (letters, digits, punctuation, space char)
    if (key.kind == QStringLiteral("char")) {
        // Determine which symbol to produce given current shift/caps state.
        QString base = key.symbol.isEmpty() ? key.label : key.symbol;
        if (base.isEmpty() && key.action == QStringLiteral("space")) base = QStringLiteral(" ");

        QString toType = base;

        const bool letter = isLetterLabel(key.label) || (key.label.size() == 1 && key.label.at(0).isLetter());
        const bool hasSecondary = !key.secondaryLabel.isEmpty();

        if (letter && !hasSecondary) {
            // Letter key: Caps affects letters only; Shift XOR Caps determines case (Shift+Caps -> lowercase)
            const bool upper = (m_shiftActive != m_capsLockActive);
            QChar c = key.label.at(0);
            c = upper ? c.toUpper() : c.toLower();
            toType = QString(c);
        } else if (hasSecondary) {
            // Two-symbol key (digits/punct). Shift selects secondary; Caps does NOT affect letters-only rule here.
            toType = m_shiftActive ? key.secondaryLabel : base;
            if (toType.isEmpty()) toType = base;
        } else {
            // Other char (e.g. space)
            toType = base;
        }

        if (toType.isEmpty()) {
            m.unsupported = true;
            m.reason = QStringLiteral("No symbol to type for key '%1'").arg(key.keyId);
            return m;
        }

        // Resolve character to keysym
        unsigned long ks = NoSymbol;
        if (toType == QStringLiteral(" ")) {
            ks = XK_space;
        } else if (toType.size() == 1) {
            const uint ucs = toType.at(0).unicode();
            if (ucs >= 0x20 && ucs <= 0x7e) {
                ks = static_cast<unsigned long>(ucs);
            } else if (ucs >= 0xa0 && ucs <= 0xff) {
                ks = static_cast<unsigned long>(ucs);
            } else {
                ks = static_cast<unsigned long>(0x01000000u | ucs);
            }
        } else {
            m.unsupported = true;
            m.reason = QStringLiteral("Multi-character symbol not supported for key '%1'").arg(key.keyId);
            return m;
        }

        const unsigned int kc = keysymToKeycode(ks);
        if (kc == 0 || !hasCurrentKeysym(kc, ks)) {
            m.unsupported = true;
            m.reason = QStringLiteral("Character '%1' is not on the active layout (no remapping).").arg(toType);
            return m;
        }

        m.valid = true;
        m.keycode = kc;
        m.keysym = ks;
        return m;
    }

    // Other kinds not handled
    m.unsupported = true;
    m.reason = QStringLiteral("Key kind not handled: %1").arg(key.kind);
    return m;
}

InjectionResult X11Backend::canProduce(const KeyAction& key) const {
    if (!m_caps.canInject) {
        return InjectionResult{false, false, QStringLiteral("Injection unavailable: %1").arg(m_caps.statusMessage)};
    }
    // Sticky modifier control keys are handled as UI state (no tap injection) - "producible" as control.
    if (key.kind == QStringLiteral("modifier") && isStickyModifierAction(key.action)) {
        return InjectionResult{true, false, QStringLiteral("Sticky modifier handled as state/bracketing (no tap injection)")};
    }
    const Mapping m = resolveKey(key);
    if (m.valid) return InjectionResult{true, false, QString()};
    if (m.unsupported) return InjectionResult{false, true, m.reason};
    return InjectionResult{false, false, m.reason.isEmpty() ? QStringLiteral("Cannot produce key") : m.reason};
}

InjectionResult X11Backend::injectKeycodeLogged(unsigned int keycode, bool press, const char* reason) const {
    if (!m_display || !m_caps.canInject) {
        if (debugKeysEnabled()) {
            std::fprintf(stderr, "[X11Backend] XTestFakeKeyEvent SKIP keycode=%u %s reason=%s (backend not ready)\n",
                         keycode, pressReleaseStr(press), reason ? reason : "");
            std::fflush(stderr);
        }
        return InjectionResult{false, false, QStringLiteral("X11 backend not ready for injection")};
    }
    if (keycode == 0) {
        if (debugKeysEnabled()) {
            std::fprintf(stderr, "[X11Backend] XTestFakeKeyEvent SKIP invalid keycode reason=%s\n", reason ? reason : "");
            std::fflush(stderr);
        }
        return InjectionResult{false, false, QStringLiteral("Invalid keycode")};
    }
    // XTestFakeKeyEvent returns 1 on success, 0 on failure. Flush after each call for deterministic ordering.
    const int rc = XTestFakeKeyEvent(m_display, static_cast<unsigned int>(keycode), press ? True : False, CurrentTime);
    XFlush(m_display);
    if (debugKeysEnabled()) {
        std::fprintf(stderr, "[X11Backend] XTestFakeKeyEvent keycode=%u %s rc=%d XFlush=1 reason=%s\n",
                     keycode, pressReleaseStr(press), rc, reason ? reason : "");
        std::fflush(stderr);
    }
    if (rc == 0) {
        return InjectionResult{false, false, QStringLiteral("XTestFakeKeyEvent failed")};
    }
    return InjectionResult{true, false, QString()};
}

InjectionResult X11Backend::injectKeycode(unsigned int keycode, bool press) const {
    return injectKeycodeLogged(keycode, press, "direct");
}

void X11Backend::applyModifierBracketForPress(const KeyAction& key) {
    // Do not bracket around sticky modifier control keys themselves or lock toggles.
    if (key.kind == QStringLiteral("modifier") || key.kind == QStringLiteral("lock")) return;

    // Sticky/locked modifiers: press right before the next key press (per-key bracketing).
    // This avoids holding modifiers while armed (crash safety) and provides Shift for this key.
    if (m_shiftActive && !m_shiftPhysDown) {
        m_shiftBracketKeycode = keysymToKeycode(XK_Shift_L);
        if (m_shiftBracketKeycode != 0) {
            auto r = injectKeycodeLogged(m_shiftBracketKeycode, true, "bracket Shift_L down (before target press)");
            m_shiftPhysDown = r.ok;
        } else {
            if (debugKeysEnabled()) {
                std::fprintf(stderr, "[X11Backend] bracket Shift_L: no keycode in active mapping\n");
                std::fflush(stderr);
            }
        }
    }
    if (m_ctrlActive && !m_ctrlPhysDown) {
        m_ctrlBracketKeycode = keysymToKeycode(XK_Control_L);
        if (m_ctrlBracketKeycode != 0) {
            auto r = injectKeycodeLogged(m_ctrlBracketKeycode, true, "bracket Control_L down (before target press)");
            m_ctrlPhysDown = r.ok;
        } else {
            if (debugKeysEnabled()) {
                std::fprintf(stderr, "[X11Backend] bracket Control_L: no keycode in active mapping\n");
                std::fflush(stderr);
            }
        }
    }
    if (m_altActive && !m_altPhysDown) {
        m_altBracketKeycode = keysymToKeycode(XK_Alt_L);
        if (m_altBracketKeycode != 0) {
            auto r = injectKeycodeLogged(m_altBracketKeycode, true, "bracket Alt_L down (before target press)");
            m_altPhysDown = r.ok;
        } else {
            if (debugKeysEnabled()) {
                std::fprintf(stderr, "[X11Backend] bracket Alt_L: no keycode in active mapping\n");
                std::fflush(stderr);
            }
        }
    }
    if (m_superActive && !m_superPhysDown) {
        m_superBracketKeycode = keysymToKeycode(XK_Super_L);
        if (m_superBracketKeycode != 0) {
            auto r = injectKeycodeLogged(m_superBracketKeycode, true, "bracket Super_L down (before target press)");
            m_superPhysDown = r.ok;
        } else {
            if (debugKeysEnabled()) {
                std::fprintf(stderr, "[X11Backend] bracket Super_L: no keycode in active mapping\n");
                std::fflush(stderr);
            }
        }
    }
}

void X11Backend::applyModifierBracketForRelease(const KeyAction& key) {
    if (key.kind == QStringLiteral("modifier") || key.kind == QStringLiteral("lock")) return;

    // Release bracketed modifiers right after the target key release (reverse order).
    if (m_superPhysDown && m_superBracketKeycode != 0) {
        injectKeycodeLogged(m_superBracketKeycode, false, "bracket Super_L up (after target release)");
        m_superPhysDown = false;
        m_superBracketKeycode = 0;
    }
    if (m_altPhysDown && m_altBracketKeycode != 0) {
        injectKeycodeLogged(m_altBracketKeycode, false, "bracket Alt_L up (after target release)");
        m_altPhysDown = false;
        m_altBracketKeycode = 0;
    }
    if (m_ctrlPhysDown && m_ctrlBracketKeycode != 0) {
        injectKeycodeLogged(m_ctrlBracketKeycode, false, "bracket Control_L up (after target release)");
        m_ctrlPhysDown = false;
        m_ctrlBracketKeycode = 0;
    }
    if (m_shiftPhysDown && m_shiftBracketKeycode != 0) {
        injectKeycodeLogged(m_shiftBracketKeycode, false, "bracket Shift_L up (after target release)");
        m_shiftPhysDown = false;
        m_shiftBracketKeycode = 0;
    }
}

void X11Backend::releaseAllModifiers() {
    if (!m_display) {
        m_shiftPhysDown = m_ctrlPhysDown = m_altPhysDown = m_superPhysDown = false;
        m_shiftBracketKeycode = m_ctrlBracketKeycode = m_altBracketKeycode = m_superBracketKeycode = 0;
        return;
    }
    // Safety net on exit: release any modifiers we injected/hold.
    if (m_superPhysDown && m_superBracketKeycode != 0) {
        injectKeycodeLogged(m_superBracketKeycode, false, "safety release Super_L (exit)");
    }
    if (m_altPhysDown && m_altBracketKeycode != 0) {
        injectKeycodeLogged(m_altBracketKeycode, false, "safety release Alt_L (exit)");
    }
    if (m_ctrlPhysDown && m_ctrlBracketKeycode != 0) {
        injectKeycodeLogged(m_ctrlBracketKeycode, false, "safety release Control_L (exit)");
    }
    if (m_shiftPhysDown && m_shiftBracketKeycode != 0) {
        injectKeycodeLogged(m_shiftBracketKeycode, false, "safety release Shift_L (exit)");
    }
    m_shiftPhysDown = m_ctrlPhysDown = m_altPhysDown = m_superPhysDown = false;
    m_shiftBracketKeycode = m_ctrlBracketKeycode = m_altBracketKeycode = m_superBracketKeycode = 0;
}

void X11Backend::shutdown() {
    // Clean shutdown: no backend threads/timers/notifiers to stop/join in this implementation.
    // Release any held modifiers, then close the X11 display/connection.
    releaseAllModifiers();
    closeDisplay();
}

InjectionResult X11Backend::keyPressed(const KeyAction& key) {
    // Sticky modifiers (Shift/Ctrl/Alt/Super): do NOT inject an immediate tap.
    // They are armed/latched/locked in UI/controller state and applied via per-key bracketing.
    if (key.kind == QStringLiteral("modifier") && isStickyModifierAction(key.action)) {
        const Mapping mm = resolveKey(key);
        if (debugKeysEnabled()) {
            std::fprintf(stderr, "keyevent backend=x11 id=%s action=%s state=press keysym=0x%lx reply=ok(no-tap,sticky)\n",
                         key.keyId.toUtf8().constData(), key.action.toUtf8().constData(), mm.keysym);
            std::fprintf(stderr, "[X11Backend] keyPressed id=%s action=%s -> NO XTest tap (sticky modifier handled by UI state/bracketing)\n",
                         key.keyId.toUtf8().constData(), key.action.toUtf8().constData());
            std::fflush(stderr);
        }
        return InjectionResult{true, false, QString()};
    }

    const Mapping m = resolveKey(key);
    if (m.unsupported) {
        if (debugKeysEnabled()) {
            std::fprintf(stderr, "keyevent backend=x11 id=%s action=%s state=press keysym=0x%lx reply=unsupported:%s\n",
                         key.keyId.toUtf8().constData(), key.action.toUtf8().constData(), m.keysym, m.reason.toUtf8().constData());
            std::fprintf(stderr, "[X11Backend] keyPressed id=%s action=%s unsupported: %s\n",
                         key.keyId.toUtf8().constData(), key.action.toUtf8().constData(), m.reason.toUtf8().constData());
            std::fflush(stderr);
        }
        return InjectionResult{false, true, m.reason};
    }
    if (!m.valid) {
        if (debugKeysEnabled()) {
            std::fprintf(stderr, "keyevent backend=x11 id=%s action=%s state=press keysym=0x%lx reply=error:%s\n",
                         key.keyId.toUtf8().constData(), key.action.toUtf8().constData(), m.keysym, m.reason.toUtf8().constData());
            std::fprintf(stderr, "[X11Backend] keyPressed id=%s action=%s invalid: %s\n",
                         key.keyId.toUtf8().constData(), key.action.toUtf8().constData(), m.reason.toUtf8().constData());
            std::fflush(stderr);
        }
        return InjectionResult{false, false, m.reason.isEmpty() ? QStringLiteral("Cannot resolve key") : m.reason};
    }

    // For target keys, bracket active sticky modifiers: modifier press before target press.
    applyModifierBracketForPress(key);
    const QByteArray reason = QStringLiteral("target press id=%1 action=%2").arg(key.keyId, key.action).toUtf8();
    const auto r = injectKeycodeLogged(m.keycode, true, reason.constData());
    if (debugKeysEnabled()) {
        std::fprintf(stderr, "keyevent backend=x11 id=%s action=%s state=press keysym=0x%lx keycode=%u reply=%s\n",
                     key.keyId.toUtf8().constData(), key.action.toUtf8().constData(), m.keysym, m.keycode,
                     r.ok ? "ok" : (r.unsupported ? "unsupported" : r.message.toUtf8().constData()));
        std::fflush(stderr);
    }
    return r;
}

InjectionResult X11Backend::keyReleased(const KeyAction& key) {
    if (key.kind == QStringLiteral("modifier") && isStickyModifierAction(key.action)) {
        const Mapping mm = resolveKey(key);
        if (debugKeysEnabled()) {
            std::fprintf(stderr, "keyevent backend=x11 id=%s action=%s state=release keysym=0x%lx reply=ok(no-tap,sticky)\n",
                         key.keyId.toUtf8().constData(), key.action.toUtf8().constData(), mm.keysym);
            std::fprintf(stderr, "[X11Backend] keyReleased id=%s action=%s -> NO XTest tap (sticky modifier handled by UI state/bracketing)\n",
                         key.keyId.toUtf8().constData(), key.action.toUtf8().constData());
            std::fflush(stderr);
        }
        return InjectionResult{true, false, QString()};
    }

    const Mapping m = resolveKey(key);
    if (m.unsupported) {
        if (debugKeysEnabled()) {
            std::fprintf(stderr, "keyevent backend=x11 id=%s action=%s state=release keysym=0x%lx reply=unsupported:%s\n",
                         key.keyId.toUtf8().constData(), key.action.toUtf8().constData(), m.keysym, m.reason.toUtf8().constData());
            std::fflush(stderr);
        }
        return InjectionResult{false, true, m.reason};
    }
    if (!m.valid) {
        if (debugKeysEnabled()) {
            std::fprintf(stderr, "keyevent backend=x11 id=%s action=%s state=release keysym=0x%lx reply=error:%s\n",
                         key.keyId.toUtf8().constData(), key.action.toUtf8().constData(), m.keysym, m.reason.toUtf8().constData());
            std::fflush(stderr);
        }
        return InjectionResult{false, false, m.reason.isEmpty() ? QStringLiteral("Cannot resolve key") : m.reason};
    }

    const QByteArray reason = QStringLiteral("target release id=%1 action=%2").arg(key.keyId, key.action).toUtf8();
    const auto r = injectKeycodeLogged(m.keycode, false, reason.constData());
    if (debugKeysEnabled()) {
        std::fprintf(stderr, "keyevent backend=x11 id=%s action=%s state=release keysym=0x%lx keycode=%u reply=%s\n",
                     key.keyId.toUtf8().constData(), key.action.toUtf8().constData(), m.keysym, m.keycode,
                     r.ok ? "ok" : (r.unsupported ? "unsupported" : r.message.toUtf8().constData()));
        std::fflush(stderr);
    }
    // Release bracketed modifiers right after target key release.
    applyModifierBracketForRelease(key);
    return r;
}

} // namespace osk::backend::x11
