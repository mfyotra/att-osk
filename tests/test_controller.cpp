#include <QtTest>

#include "controller/KeyboardController.h"

using namespace osk::controller;
using osk::layout::KeyRole;
using osk::layout::LockMask;
using osk::layout::LogicalState;
using osk::layout::ModifierMask;
using osk::layout::hasLock;
using osk::layout::hasModifier;

class ControllerTest : public QObject {
    Q_OBJECT

private slots:
    void logicalStateAggregatesByRole();
    void effectiveStateIncludesPressedModifier();
    void effectiveStateTogglesCapsLock();
    void letterTapClearsLatchedModifier();
    void idsWithoutRoleNeverReachTheBackendState();
};

static void latch(KeyboardController& c, const QString& id) {
    c.onKeyPressed(id);
    c.onKeyReleased(id);
}

void ControllerTest::logicalStateAggregatesByRole() {
    KeyboardController c;
    c.registerKey(QStringLiteral("lshift"), true, true, false, false, KeyRole::Shift);
    c.registerKey(QStringLiteral("rshift"), true, true, false, false, KeyRole::Shift);
    c.registerKey(QStringLiteral("lctrl"), true, true, false, false, KeyRole::Ctrl);
    c.registerKey(QStringLiteral("ralt"), true, true, false, false, KeyRole::Alt);
    c.registerKey(QStringLiteral("lwin"), true, true, false, false, KeyRole::Super);
    c.registerKey(QStringLiteral("a"), false, false, false, false, KeyRole::None);

    QVERIFY(c.logicalState().modifiers == ModifierMask::None);

    latch(c, QStringLiteral("lctrl"));
    latch(c, QStringLiteral("ralt"));
    const LogicalState state = c.logicalState();
    QVERIFY(hasModifier(state.modifiers, ModifierMask::Ctrl));
    QVERIFY(hasModifier(state.modifiers, ModifierMask::Alt));
    QVERIFY(!hasModifier(state.modifiers, ModifierMask::Shift));
    QVERIFY(!hasModifier(state.modifiers, ModifierMask::Super));
    QVERIFY(state.locks == LockMask::None);
}

void ControllerTest::effectiveStateIncludesPressedModifier() {
    KeyboardController c;
    c.registerKey(QStringLiteral("lshift"), true, true, false, false, KeyRole::Shift);
    c.registerKey(QStringLiteral("rshift"), true, true, false, false, KeyRole::Shift);
    c.registerKey(QStringLiteral("a"), false, false, false, false, KeyRole::None);

    latch(c, QStringLiteral("lshift"));
    QVERIFY(hasModifier(c.logicalState().modifiers, ModifierMask::Shift));

    // A target key sees the latched shift.
    QVERIFY(hasModifier(c.effectiveState(QStringLiteral("a")).modifiers, ModifierMask::Shift));

    // The other, still-Off shift key evaluated as "not Off" while pressed, as the UI always
    // did before the mask API; lock that behavior so this refactor cannot change it silently.
    QVERIFY(!hasModifier(c.effectiveState(QStringLiteral("rshift")).modifiers, ModifierMask::Shift));
}

void ControllerTest::effectiveStateTogglesCapsLock() {
    KeyboardController c;
    c.registerKey(QStringLiteral("capslock"), false, false, true, true, KeyRole::CapsLock);
    c.registerKey(QStringLiteral("a"), false, false, false, false, KeyRole::None);

    QVERIFY(!hasLock(c.logicalState().locks, LockMask::CapsLock));
    // The press that turns Caps on is evaluated in the state it is about to switch to.
    QVERIFY(hasLock(c.effectiveState(QStringLiteral("capslock")).locks, LockMask::CapsLock));

    latch(c, QStringLiteral("capslock"));
    QVERIFY(hasLock(c.logicalState().locks, LockMask::CapsLock));
    QVERIFY(hasLock(c.effectiveState(QStringLiteral("a")).locks, LockMask::CapsLock));
    // The next press will turn it off.
    QVERIFY(!hasLock(c.effectiveState(QStringLiteral("capslock")).locks, LockMask::CapsLock));

    latch(c, QStringLiteral("capslock"));
    QVERIFY(!hasLock(c.logicalState().locks, LockMask::CapsLock));
}

void ControllerTest::letterTapClearsLatchedModifier() {
    KeyboardController c;
    c.registerKey(QStringLiteral("lshift"), true, true, false, false, KeyRole::Shift);
    c.registerKey(QStringLiteral("a"), false, false, false, false, KeyRole::None);

    latch(c, QStringLiteral("lshift"));
    QVERIFY(hasModifier(c.logicalState().modifiers, ModifierMask::Shift));

    latch(c, QStringLiteral("a"));
    QVERIFY(c.logicalState().modifiers == ModifierMask::None);
}

void ControllerTest::idsWithoutRoleNeverReachTheBackendState() {
    KeyboardController c;
    // Modifier-like key without a role: state stays logical-only, no mask bit is produced.
    c.registerKey(QStringLiteral("custom-mod"), true, true, false, false, KeyRole::None);
    c.registerKey(QStringLiteral("custom-lock"), false, false, true, true, KeyRole::None);

    latch(c, QStringLiteral("custom-mod"));
    latch(c, QStringLiteral("custom-lock"));
    QVERIFY(c.logicalState().modifiers == ModifierMask::None);
    QVERIFY(c.logicalState().locks == LockMask::None);
}

QTEST_GUILESS_MAIN(ControllerTest)
#include "test_controller.moc"
