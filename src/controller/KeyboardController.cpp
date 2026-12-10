#include "controller/KeyboardController.h"

#include <QtGlobal>

#include <cstdio>

namespace osk::controller {

namespace {
const char* modStateName(ModifierState s) {
    switch (s) {
        case ModifierState::Off: return "Off";
        case ModifierState::Latched: return "Latched";
        case ModifierState::Locked: return "Locked";
    }
    return "?";
}

bool debugKeysEnabled() {
    static const bool enabled = qEnvironmentVariableIntValue("OSK_DEBUG_KEYS") == 1;
    return enabled;
}
} // namespace

KeyboardController::KeyboardController(QObject* parent) : QObject(parent) {}

void KeyboardController::registerKey(const QString& id, bool isModifier, bool stickyEligible,
                                     bool isLock, bool toggleLock, osk::layout::KeyRole role) {
    KeyInfo info;
    info.isModifier = isModifier;
    info.stickyEligible = stickyEligible;
    info.isLock = isLock;
    info.toggleLock = toggleLock;
    info.role = role;
    m_keyInfo.insert(id, info);
    if (isModifier) {
        m_modState.insert(id, ModifierState::Off);
    }
    if (isLock) {
        m_lockState.insert(id, false);
    }
}

void KeyboardController::onKeyPressed(const QString& id, bool skipLockToggle) {
    if (m_pressed.contains(id)) return;
    m_pressed.insert(id);
    emit keyStateChanged(id);

    const KeyInfo info = m_keyInfo.value(id);

    if (info.isLock && info.toggleLock) {
        // The platform may own this lock (X11 server state): do not guess a toggle. The UI
        // mirrors the platform value instead; see KeyboardWindow::handleKeyPress.
        if (skipLockToggle) return;
        const bool current = m_lockState.value(id, false);
        setLockActive(id, !current);
        return;
    }

    if (info.isModifier && info.stickyEligible) {
        const ModifierState current = m_modState.value(id, ModifierState::Off);
        if (debugKeysEnabled()) {
            std::fprintf(stderr, "[Controller] sticky modifier press id=%s before=%s\n",
                         id.toUtf8().constData(), modStateName(current));
            std::fflush(stderr);
        }
        if (current == ModifierState::Off) {
            setModifierState(id, ModifierState::Latched);
        } else if (current == ModifierState::Latched) {
            // Second press while latched: lock it (sticky behavior)
            setModifierState(id, ModifierState::Locked);
        } else {
            setModifierState(id, ModifierState::Off);
        }
    }
}

void KeyboardController::onKeyReleased(const QString& id) {
    if (!m_pressed.contains(id)) return;
    m_pressed.remove(id);
    emit keyStateChanged(id);

    const KeyInfo info = m_keyInfo.value(id);
    // Non-modifier, non-lock key tap: clear latched modifiers (sticky semantics)
    if (!info.isModifier && !info.isLock) {
        clearLatchedModifiers();
    }
}

bool KeyboardController::isPressed(const QString& id) const {
    return m_pressed.contains(id);
}

ModifierState KeyboardController::modifierState(const QString& id) const {
    return m_modState.value(id, ModifierState::Off);
}

bool KeyboardController::isLockActive(const QString& id) const {
    return m_lockState.value(id, false);
}

osk::layout::KeyRole KeyboardController::roleOf(const QString& id) const {
    return m_keyInfo.value(id).role;
}

osk::layout::LogicalState KeyboardController::logicalState() const {
    osk::layout::LogicalState state;
    for (auto it = m_modState.constBegin(); it != m_modState.constEnd(); ++it) {
        if (it.value() == ModifierState::Off) continue;
        const auto role = roleOf(it.key());
        if (osk::layout::isModifierRole(role)) {
            state.modifiers = state.modifiers | osk::layout::modifierMaskForRole(role);
        }
    }
    for (auto it = m_lockState.constBegin(); it != m_lockState.constEnd(); ++it) {
        if (!it.value()) continue;
        state.locks = state.locks | osk::layout::lockMaskForRole(roleOf(it.key()));
    }
    return state;
}

osk::layout::LogicalState KeyboardController::effectiveState(const QString& pressedId) const {
    osk::layout::LogicalState state = logicalState();
    const KeyInfo info = m_keyInfo.value(pressedId);

    // Sticky modifier key: this press toggles it, and the old UI evaluated it as "not Off"
    // (Off -> Latched, Latched -> Locked, Locked -> Off). Keep that exact behavior.
    if (info.isModifier && info.stickyEligible && osk::layout::isModifierRole(info.role)) {
        const bool active = modifierState(pressedId) != ModifierState::Off;
        state.modifiers = osk::layout::withModifier(
            state.modifiers, osk::layout::modifierMaskForRole(info.role), active);
    }

    // Toggle lock key: the state it is about to switch to.
    if (info.isLock && info.toggleLock && info.role == osk::layout::KeyRole::CapsLock) {
        state.locks = osk::layout::withLock(
            state.locks, osk::layout::LockMask::CapsLock, !isLockActive(pressedId));
    }
    return state;
}

void KeyboardController::setModifierState(const QString& id, ModifierState state) {
    const auto it = m_modState.find(id);
    if (it == m_modState.end()) return;
    if (it.value() == state) return;
    it.value() = state;
    emit modifierStateChanged(id, static_cast<int>(state));
}

void KeyboardController::setLockActive(const QString& id, bool active) {
    const auto it = m_lockState.find(id);
    if (it == m_lockState.end()) return;
    if (it.value() == active) return;
    it.value() = active;
    emit lockStateChanged(id, active);
}

void KeyboardController::clearLatchedModifiers() {
    for (auto it = m_modState.begin(); it != m_modState.end(); ++it) {
        if (it.value() == ModifierState::Latched) {
            if (debugKeysEnabled()) {
                std::fprintf(stderr, "[Controller] clear latched modifier id=%s (after non-modifier key)\n",
                             it.key().toUtf8().constData());
                std::fflush(stderr);
            }
            const QString id = it.key();
            it.value() = ModifierState::Off;
            emit modifierStateChanged(id, static_cast<int>(ModifierState::Off));
        }
    }
}

} // namespace osk::controller
