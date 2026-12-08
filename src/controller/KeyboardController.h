#pragma once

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

    void registerKey(const QString& id, bool isModifier, bool stickyEligible, bool isLock, bool toggleLock);

    void onKeyPressed(const QString& id, bool skipLockToggle = false);
    void onKeyReleased(const QString& id);

    bool isPressed(const QString& id) const;
    ModifierState modifierState(const QString& id) const;
    bool isLockActive(const QString& id) const;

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
    };

    QHash<QString, KeyInfo> m_keyInfo;
    QSet<QString> m_pressed;
    QHash<QString, ModifierState> m_modState;
    QHash<QString, bool> m_lockState;
};

} // namespace osk::controller
