#pragma once

#include "backend/interface/InputBackend.h"

#include <QHash>
#include <QObject>
#include <QString>

struct _XDisplay;
typedef struct _XDisplay Display;
class QSocketNotifier;

namespace osk::backend::x11 {

class X11Backend : public QObject, public InputBackend {
    Q_OBJECT
public:
    explicit X11Backend(QObject* parent = nullptr);
    ~X11Backend() override;

    BackendCapabilities probe() override;
    const BackendCapabilities& capabilities() const override { return m_caps; }

    void applyWindowHints(uintptr_t nativeWindowId) override;

    InjectionResult keyPressed(const KeyAction& key) override;
    InjectionResult keyReleased(const KeyAction& key) override;

    void setLogicalState(const osk::layout::LogicalState& state) override { m_logical = state; }

    void releaseAllModifiers() override;
    void releaseAll() override;
    void shutdown() override;

    InjectionResult canProduce(const KeyAction& key) const override;

    bool queryLockState(const QString& action, bool* active) override;

    // Exposed for diagnostics (best-effort).
    bool isOpen() const { return m_display != nullptr; }

signals:
    // Emitted when the X server reports a lock-modifier change (ours or a physical keyboard).
    void lockStatesChanged();

private slots:
    void processXEvents();

private:
    struct Mapping {
        bool valid = false;
        bool unsupported = false;
        unsigned int keycode = 0; // X keycode
        unsigned long keysym = 0; // keysym for logging/diagnostics
        bool isModifierKey = false; // sticky modifier key itself (shift/ctrl/alt/super)
        bool isLockKey = false;     // lock key (e.g. caps lock) toggled by tap
        QString reason;
    };

    bool openDisplay();
    void closeDisplay();
    bool setupLockStateWatch();
    void teardownLockStateWatch();

    Mapping resolveKey(const KeyAction& key) const;
    unsigned int keysymToKeycode(unsigned long keysym) const;
    bool hasCurrentKeysym(unsigned int keycode, unsigned long keysym) const;

    InjectionResult injectKeycode(unsigned int keycode, bool press) const;
    InjectionResult injectKeycodeLogged(unsigned int keycode, bool press, const char* reason) const;

    bool isStickyModifierAction(const QString& action) const;
    void rememberStickyModifierAction(const QString& action);
    void applyModifierBracketForPress(const KeyAction& key);
    void applyModifierBracketForRelease(const KeyAction& key);

    Display* m_display = nullptr;
    int m_screen = 0;
    int m_xtestEventBase = 0;
    int m_xtestErrorBase = 0;
    int m_xtestMajor = 0;
    int m_xtestMinor = 0;

    // xkbcommon is not used: symbol lookup uses the X11 core keyboard mapping and lock state
    // comes from the XKB extension through Xlib.
    int m_xkbEventBase = -1;
    QSocketNotifier* m_stateNotifier = nullptr;

    BackendCapabilities m_caps;

    // Logical modifier/lock state (latched or locked) as reported by UI/controller.
    osk::layout::LogicalState m_logical;
    bool shiftActive() const {
        return osk::layout::hasModifier(m_logical.modifiers, osk::layout::ModifierMask::Shift);
    }
    bool capsLockActive() const {
        return osk::layout::hasLock(m_logical.locks, osk::layout::LockMask::CapsLock);
    }
    bool ctrlActive() const {
        return osk::layout::hasModifier(m_logical.modifiers, osk::layout::ModifierMask::Ctrl);
    }
    bool altActive() const {
        return osk::layout::hasModifier(m_logical.modifiers, osk::layout::ModifierMask::Alt);
    }
    bool superActive() const {
        return osk::layout::hasModifier(m_logical.modifiers, osk::layout::ModifierMask::Super);
    }

    // Physical modifier keys currently injected down by us for bracketing a target key.
    // Bracketing is per-key (press before target press, release after target release) so
    // modifiers are not held while armed; this avoids leaving modifiers stuck on crash.
    bool m_shiftPhysDown = false;
    bool m_ctrlPhysDown = false;
    bool m_altPhysDown = false;
    bool m_superPhysDown = false;
    unsigned int m_shiftBracketKeycode = 0;
    unsigned int m_ctrlBracketKeycode = 0;
    unsigned int m_altBracketKeycode = 0;
    unsigned int m_superBracketKeycode = 0;

    // Keysyms to bracket with, updated when the user latches that modifier key. 0 means
    // the left-side default for layouts that do not provide the key.
    unsigned long m_shiftModifierKeysym = 0;
    unsigned long m_ctrlModifierKeysym = 0;
    unsigned long m_altModifierKeysym = 0;
    unsigned long m_superModifierKeysym = 0;

    // Target keycodes successfully pressed but not yet released, keyed by layout key id.
    // The release uses this mapping so a later modifier/layout change cannot alter it.
    QHash<QString, unsigned int> m_heldTargetKeys;
};

} // namespace osk::backend::x11
