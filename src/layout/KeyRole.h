#pragma once

namespace osk::layout {

// Logical role of a modifier or lock key. Side and keysym come from the key's `action`
// (for example role Alt + action Alt_R). Optional in layout data; when absent it is
// derived from the shipped ids so existing layouts keep working.
enum class KeyRole {
    None,
    Shift,
    Ctrl,
    Alt,
    Super,
    CapsLock,
    ScrollLock,
    NumLock
};

constexpr bool isModifierRole(KeyRole role) {
    return role == KeyRole::Shift || role == KeyRole::Ctrl
        || role == KeyRole::Alt || role == KeyRole::Super;
}

constexpr bool isLockRole(KeyRole role) {
    return role == KeyRole::CapsLock || role == KeyRole::ScrollLock
        || role == KeyRole::NumLock;
}

// Logical state passed from the controller to a backend. The controller aggregates the
// per-key states by role, so backends never need to know key ids. Bits instead of five
// booleans keep the state compact and extend to Scroll/Num Lock without a new setter.
enum class ModifierMask : unsigned char {
    None = 0,
    Shift = 1u << 0,
    Ctrl = 1u << 1,
    Alt = 1u << 2,
    Super = 1u << 3
};

enum class LockMask : unsigned char {
    None = 0,
    CapsLock = 1u << 0,
    ScrollLock = 1u << 1,
    NumLock = 1u << 2
};

constexpr ModifierMask operator|(ModifierMask a, ModifierMask b) {
    return static_cast<ModifierMask>(static_cast<unsigned char>(a) | static_cast<unsigned char>(b));
}

constexpr ModifierMask operator&(ModifierMask a, ModifierMask b) {
    return static_cast<ModifierMask>(static_cast<unsigned char>(a) & static_cast<unsigned char>(b));
}

constexpr LockMask operator|(LockMask a, LockMask b) {
    return static_cast<LockMask>(static_cast<unsigned char>(a) | static_cast<unsigned char>(b));
}

constexpr LockMask operator&(LockMask a, LockMask b) {
    return static_cast<LockMask>(static_cast<unsigned char>(a) & static_cast<unsigned char>(b));
}

constexpr bool hasModifier(ModifierMask mask, ModifierMask bit) {
    return (mask & bit) != ModifierMask::None;
}

constexpr bool hasLock(LockMask mask, LockMask bit) {
    return (mask & bit) != LockMask::None;
}

constexpr ModifierMask modifierMaskForRole(KeyRole role) {
    switch (role) {
    case KeyRole::Shift: return ModifierMask::Shift;
    case KeyRole::Ctrl: return ModifierMask::Ctrl;
    case KeyRole::Alt: return ModifierMask::Alt;
    case KeyRole::Super: return ModifierMask::Super;
    default: return ModifierMask::None;
    }
}

constexpr LockMask lockMaskForRole(KeyRole role) {
    switch (role) {
    case KeyRole::CapsLock: return LockMask::CapsLock;
    case KeyRole::ScrollLock: return LockMask::ScrollLock;
    case KeyRole::NumLock: return LockMask::NumLock;
    default: return LockMask::None;
    }
}

// Set or clear one bit, used when the pressed key itself changes that part of the state.
constexpr ModifierMask withModifier(ModifierMask mask, ModifierMask bit, bool on) {
    return on ? (mask | bit)
              : static_cast<ModifierMask>(static_cast<unsigned char>(mask)
                                          & ~static_cast<unsigned char>(bit));
}

constexpr LockMask withLock(LockMask mask, LockMask bit, bool on) {
    return on ? (mask | bit)
              : static_cast<LockMask>(static_cast<unsigned char>(mask)
                                      & ~static_cast<unsigned char>(bit));
}

struct LogicalState {
    ModifierMask modifiers = ModifierMask::None;
    LockMask locks = LockMask::None;
};

} // namespace osk::layout
