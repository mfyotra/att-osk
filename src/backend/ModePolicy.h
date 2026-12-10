#pragma once

#include <QString>

namespace osk::backend {

// Backend selection for one run. There is no persisted mode: a config edit must not be able
// to bypass the portal on Wayland, and on X11 auto already means XTEST.
enum class BackendMode {
    Auto,
    X11,
    Wayland
};

// Parse OSK_BACKEND (or any user-supplied value). Unknown and empty values mean Auto.
BackendMode parseBackendMode(const QString& raw);

// The modes as read from the environment. Kept free of display-server headers so the
// selection table can be unit-tested without X11, Wayland, or a portal.
BackendMode backendModeFromEnvironment();
bool sessionIsWayland();

// Selection rules:
// - Explicit x11/wayland honour the request.
// - Auto on an X11 session uses XTEST.
// - Auto on a Wayland session is portal only. X11 must be an explicit opt-in there so the
//   desktop portal permission stays the real gate; auto never falls back to XTEST.
bool portalAllowed(BackendMode mode, bool waylandSession);
bool x11Allowed(BackendMode mode, bool waylandSession);

// Stable lowercase name for status text and debug output ("auto", "x11", "wayland").
QString backendModeName(BackendMode mode);

} // namespace osk::backend
