#pragma once

#include "layout/KeyRole.h"

#include <QString>
#include <QStringList>
#include <cstdint>

namespace osk::layout { struct LayoutKey; }

namespace osk::backend {

// Coarse state behind the human-readable status. The UI switches on this instead of
// matching substrings in statusMessage, so wording changes cannot alter behavior.
enum class BackendStatus {
    Unknown,
    Idle,
    WaitingPermission,
    Ready,
    Denied,
    Unavailable
};

struct BackendCapabilities {
    bool canInject = false;
    BackendStatus status = BackendStatus::Unknown;
    QString backendName;
    QString statusMessage; // truthful human-readable status/limitations
    QStringList limitations;
};

struct InjectionResult {
    bool ok = false;
    bool unsupported = false;
    QString message; // e.g. "Character not on active layout"
};

// Backend-neutral key description for injection requests.
struct KeyAction {
    QString keyId;
    QString label;
    QString secondaryLabel;
    QString symbol;     // base symbol from layout
    QString action;     // semantic action name (Return, BackSpace, Tab, Escape, space, Shift_L, ...)
    QString kind;       // "char","modifier","lock","action","navigation"
    bool isLetter = false;
};

class InputBackend {
public:
    virtual ~InputBackend() = default;

    virtual BackendCapabilities probe() = 0;
    virtual const BackendCapabilities& capabilities() const = 0;

    // Apply platform-specific window hints (e.g. X11 WM hints). nativeWindowId is platform window handle (WId/XID).
    // Default no-op for backends/platforms where not applicable. Must not require UI to include platform headers.
    virtual void applyWindowHints(uintptr_t nativeWindowId) { (void)nativeWindowId; }

    // Called on key press/release from UI. Backend is responsible for injection if capable.
    virtual InjectionResult keyPressed(const KeyAction& key) = 0;
    virtual InjectionResult keyReleased(const KeyAction& key) = 0;

    // Logical modifier/lock state owned by the controller and passed by value. For modifiers,
    // "active" means latched or locked: the backend must not inject an immediate tap on a
    // modifier-key click and should apply the modifier around subsequent injected keys as
    // appropriate (per-key bracketing), without holding while armed.
    virtual void setLogicalState(const osk::layout::LogicalState& state) { (void)state; }

    // Safety net: release any modifier keys the backend currently holds/injected (e.g. on exit).
    virtual void releaseAllModifiers() {}

    // Safety net: release everything the backend currently holds, including target keys that
    // were pressed and not yet released. Default keeps backends without target tracking safe.
    virtual void releaseAll() { releaseAllModifiers(); }

    // Optional: report a lock state owned by the platform (for example the X11 server).
    // `action` is a semantic lock action such as "Caps_Lock" or "Scroll_Lock". Returns true
    // and writes *active when the backend can answer; false means the UI keeps its own state.
    virtual bool queryLockState(const QString& action, bool* active) {
        (void)action;
        (void)active;
        return false;
    }

    // Optional: permission recovery for backends that need an explicit user grant (portal).
    // The UI offers a retry control when canRetry() is true and calls retry() on click.
    virtual bool canRetry() const { return false; }
    virtual void retry() {}

    // Clean shutdown hook (stop/join backend threads if any, release held keys, close connections).
    // Default is safe for backends with no extra resources.
    virtual void shutdown() { releaseAll(); }

    // For reporting: is this character/action producible on the active layout?
    // Returns {ok=true} if producible/handled, {unsupported=true,msg=...} if not on active layout, or {ok=false} if backend can't inject.
    virtual InjectionResult canProduce(const KeyAction& key) const = 0;
};

} // namespace osk::backend
