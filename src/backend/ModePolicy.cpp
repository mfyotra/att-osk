#include "backend/ModePolicy.h"

#include <QByteArray>
#include <QtGlobal>

namespace osk::backend {

BackendMode parseBackendMode(const QString& raw) {
    const QString value = raw.trimmed().toLower();
    if (value == QLatin1String("x11")) return BackendMode::X11;
    if (value == QLatin1String("wayland")) return BackendMode::Wayland;
    return BackendMode::Auto;
}

BackendMode backendModeFromEnvironment() {
    return parseBackendMode(QString::fromLocal8Bit(qgetenv("OSK_BACKEND")));
}

bool sessionIsWayland() {
    const QByteArray sessionType = qgetenv("XDG_SESSION_TYPE");
    return sessionType == "wayland" || qEnvironmentVariableIsSet("WAYLAND_DISPLAY");
}

bool portalAllowed(BackendMode mode, bool waylandSession) {
    switch (mode) {
    case BackendMode::Wayland:
        return true;
    case BackendMode::Auto:
        return waylandSession;
    case BackendMode::X11:
        return false;
    }
    return false;
}

bool x11Allowed(BackendMode mode, bool waylandSession) {
    switch (mode) {
    case BackendMode::X11:
        return true;
    case BackendMode::Auto:
        return !waylandSession;
    case BackendMode::Wayland:
        return false;
    }
    return false;
}

QString backendModeName(BackendMode mode) {
    switch (mode) {
    case BackendMode::X11:
        return QStringLiteral("x11");
    case BackendMode::Wayland:
        return QStringLiteral("wayland");
    case BackendMode::Auto:
        return QStringLiteral("auto");
    }
    return QStringLiteral("auto");
}

} // namespace osk::backend
