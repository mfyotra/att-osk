#pragma once

#include "layout/KeyRole.h"

#include <QObject>
#include <QSet>
#include <QString>
#include <QHash>

namespace osk::controller {

enum class ModifierState {
    Off = 0,
    Latched = 1,
    Locked = 2
};

class KeyboardController : public QObject {
    Q_OBJECT

public:
    explicit KeyboardController(QObject* parent = nullptr);

    void registerKey(const QString& id, bool isModifier, bool stickyEligible, bool isLock,
                     bool toggleLock, osk::layout::KeyRole role = osk::layout::KeyRole::None);

    void onKeyPressed(const QString& id, bool skipLockToggle = false);
    void onKeyReleased(const QString& id);

    bool isPressed(const QString& id) const;
    ModifierState modifierState(const QString& id) const;
    bool isLockActive(const QString& id) const;
    osk::layout::KeyRole roleOf(const QString& id) const;

    // State aggregated by role, so nobody outside the controller has to know key ids.
    osk::layout::LogicalState logicalState() const;

    // Logical state to apply while `pressedId` is being pressed. The pressed key's own role is
    // evaluated the way the UI always did: a sticky modifier counts as active while it is not
    // Off, and a toggle lock counts as active in the state it is about to switch to.
    osk::layout::LogicalState effectiveState(const QString& pressedId) const;

    // Update a lock indicator from a platform state (no synthetic key press).
    void setLockActive(const QString& id, bool active);

signals:
    void keyStateChanged(const QString& id);
    void modifierStateChanged(const QString& id, int state); // ModifierState as int
    void lockStateChanged(const QString& id, bool active);

private:
    void setModifierState(const QString& id, ModifierState state);
    void clearLatchedModifiers();

    struct KeyInfo {
        bool isModifier = false;
        bool stickyEligible = false;
        bool isLock = false;
        bool toggleLock = false;
        osk::layout::KeyRole role = osk::layout::KeyRole::None;
    };

    QHash<QString, KeyInfo> m_keyInfo;
    QSet<QString> m_pressed;
    QHash<QString, ModifierState> m_modState;
    QHash<QString, bool> m_lockState;
};

} // namespace osk::controller
