#include "backend/CompositeBackend.h"

#ifdef OSK_WITH_X11
#include "backend/x11/X11Backend.h"
#endif
#include "backend/wayland/PortalBackend.h"
#include "util/Debug.h"

#include <QByteArray>
#include <QtGlobal>

#include <cstdio>

namespace osk::backend {

CompositeBackend::CompositeBackend(std::shared_ptr<x11::X11Backend> x11,
                                   std::shared_ptr<wayland::PortalBackend> portal,
                                   QObject* parent)
    : BackendEvents(parent), m_x11(std::move(x11)), m_portal(std::move(portal)) {
    m_caps.backendName = QStringLiteral("Composite (X11/Wayland portal)");
    if (m_portal) {
        connect(m_portal.get(), &wayland::PortalBackend::stateChanged,
                this, &CompositeBackend::onPortalStateChanged);
    }
#ifdef OSK_WITH_X11
    if (m_x11) {
        connect(m_x11.get(), &x11::X11Backend::lockStatesChanged,
                this, &CompositeBackend::lockStatesChanged);
    }
#endif
    updateActiveAndStatus(QStringLiteral("init"));
}

CompositeBackend::~CompositeBackend() {
    shutdown();
}

bool CompositeBackend::isWaylandSession() const {
    const QByteArray st = qgetenv("XDG_SESSION_TYPE");
    return st == "wayland" || qEnvironmentVariableIsSet("WAYLAND_DISPLAY");
}

QString CompositeBackend::modeString() const {
    // Only a one-run override is honoured. There is no persisted backend mode: on Wayland a
    // config edit must not be able to bypass the portal, and on X11 auto already means XTEST.
    const QString env = QString::fromLocal8Bit(qgetenv("OSK_BACKEND")).trimmed().toLower();
    if (env == QLatin1String("auto") || env == QLatin1String("x11") || env == QLatin1String("wayland")) {
        return env;
    }
    return QStringLiteral("auto");
}

bool CompositeBackend::modeAllowsPortal() const {
    const QString m = modeString();
    if (m == QLatin1String("wayland")) return true;
    // On a Wayland session, auto means portal only. X11 must be an explicit opt-in so the
    // desktop's portal permission is the real gate for input injection.
    if (m == QLatin1String("auto")) return isWaylandSession();
    return false;
}

bool CompositeBackend::modeAllowsX11() const {
    const QString m = modeString();
    if (m == QLatin1String("x11")) return true;
    // On an X11 session there is no portal path, so auto uses X11. On Wayland, auto never
    // falls back to X11: that would bypass the portal permission prompt.
    if (m == QLatin1String("auto")) return !isWaylandSession();
    return false;
}

InputBackend* CompositeBackend::x11If() const {
#ifdef OSK_WITH_X11
    return m_x11.get();
#else
    return nullptr;
#endif
}

InputBackend* CompositeBackend::activeBackend() const {
    if (m_active == Active::Portal && m_portal) return m_portal.get();
    if (m_active == Active::X11 && x11If()) return x11If();
    return nullptr;
}

InputBackend* CompositeBackend::activeBackendForProduce() const {
    return activeBackend();
}

QString CompositeBackend::composeStatus() const {
    const QString mode = modeString();
    auto portalState = m_portal ? m_portal->state() : wayland::PortalState::Unavailable;
    auto portalStateText = [&]() -> QString {
        using S = wayland::PortalState;
        switch (portalState) {
        case S::Idle: return QStringLiteral("idle");
        case S::WaitingPermission: return QStringLiteral("waiting for permission");
        case S::Authorized: return QStringLiteral("authorized");
        case S::Denied: return QStringLiteral("denied");
        case S::Unavailable: return QStringLiteral("unavailable");
        }
        return QStringLiteral("unknown");
    };
    const bool x11Ok = x11If() && x11If()->capabilities().canInject;

    QString activeStr;
    if (m_active == Active::Portal) activeStr = QStringLiteral("Wayland portal");
    else if (m_active == Active::X11) activeStr = QStringLiteral("X11/XTEST");
    else activeStr = QStringLiteral("none");

    QString s = QStringLiteral("Mode: %1 | Active: %2").arg(mode, activeStr);

    if (modeAllowsPortal()) {
        s += QStringLiteral(" | Portal: %1").arg(portalStateText());
    } else {
        s += QStringLiteral(" | Portal: off");
    }
    if (modeAllowsX11()) {
        s += QStringLiteral(" | X11: %1").arg(x11Ok ? QStringLiteral("ready") : QStringLiteral("unavailable"));
    } else if (isWaylandSession() && modeString() == QLatin1String("auto")) {
        // Make the secure default explicit instead of hiding it: X11 is available but opt-in.
        s += QStringLiteral(" | X11: off (opt-in with OSK_BACKEND=x11)");
    } else {
        s += QStringLiteral(" | X11: off");
    }
    return s;
}

void CompositeBackend::updateActiveAndStatus(const QString& reason) {
    Q_UNUSED(reason);
    const bool portalAuthorized = m_portal && m_portal->state() == wayland::PortalState::Authorized;
    const bool x11Usable = x11If() && x11If()->capabilities().canInject;

    Active newActive = Active::None;
    // Selection: prefer authorized portal (covers native Wayland apps). If portal not yet
    // authorized, use X11 when usable for immediate typing (e.g. Xwayland), otherwise fall
    // back to portal so permission flow/status is shown. Switch to portal automatically once
    // authorized. No user choice.
    const bool portalUsableState = m_portal && m_portal->state() != wayland::PortalState::Unavailable
        && m_portal->state() != wayland::PortalState::Denied;
    if (modeAllowsPortal() && portalAuthorized) {
        newActive = Active::Portal;
    } else if (modeAllowsX11() && x11Usable) {
        newActive = Active::X11;
    } else if (modeAllowsPortal() && portalUsableState) {
        newActive = Active::Portal;
    }
    const bool activeChanged = (m_active != newActive);
    m_active = newActive;

    if (osk::debug::backend()) {
        const char* activeName = m_active == Active::Portal ? "portal"
            : m_active == Active::X11 ? "x11" : "none";
        std::fprintf(stderr, "[att-osk] backend active=%s mode=%s session=%s\n",
                     activeName, modeString().toUtf8().constData(),
                     isWaylandSession() ? "wayland" : "x11");
        std::fflush(stderr);
    }

    // Compose capabilities to reflect active backend (and truthful limitations)
    m_caps = BackendCapabilities{};
    auto* ab = activeBackend();
    if (m_active == Active::Portal) {
        m_caps.backendName = QStringLiteral("Wayland portal");
    } else if (m_active == Active::X11) {
        m_caps.backendName = isWaylandSession() ? QStringLiteral("X11/XTEST (X11 windows only)")
                                                : QStringLiteral("X11/XTEST");
    } else {
        m_caps.backendName = QStringLiteral("No active backend");
    }
    if (ab) {
        const auto ac = ab->capabilities();
        m_caps.canInject = ac.canInject;
        m_caps.status = ac.status;
    } else {
        m_caps.canInject = false;
        // No active backend: the portal state is still what the user needs to see (waiting,
        // denied, unavailable), so map it even though it cannot inject.
        m_caps.status = BackendStatus::Unavailable;
        if (m_portal && modeAllowsPortal()) {
            switch (m_portal->state()) {
            case wayland::PortalState::Idle:
                m_caps.status = BackendStatus::Idle;
                break;
            case wayland::PortalState::WaitingPermission:
                m_caps.status = BackendStatus::WaitingPermission;
                break;
            case wayland::PortalState::Authorized:
                m_caps.status = BackendStatus::Ready;
                break;
            case wayland::PortalState::Denied:
                m_caps.status = BackendStatus::Denied;
                break;
            case wayland::PortalState::Unavailable:
                m_caps.status = BackendStatus::Unavailable;
                break;
            }
        }
    }
    m_caps.statusMessage = composeStatus();

    // Add context limitations
    if (m_portal && modeAllowsPortal()) {
        const auto ps = m_portal->state();
        if (ps == wayland::PortalState::WaitingPermission)
            m_caps.limitations << QStringLiteral("Portal waiting for your permission; no keys are sent until you grant it.");
        else if (ps == wayland::PortalState::Denied)
            m_caps.limitations << QStringLiteral("Portal permission denied/cancelled; no keys are sent.");
        else if (ps == wayland::PortalState::Unavailable)
            m_caps.limitations << QStringLiteral("Portal unavailable/closed; no keys are sent.");
        else if (ps == wayland::PortalState::Authorized)
            m_caps.limitations << QStringLiteral("Portal authorized; injecting via RemoteDesktop NotifyKeyboardKeysym (no libei).");
    }
    if (isWaylandSession() && modeString() == QLatin1String("auto") && !portalAuthorized) {
        m_caps.limitations << QStringLiteral(
            "X11 fallback is off by default on Wayland. To opt in (X11/Xwayland windows only, "
            "not isolated by the portal), run with OSK_BACKEND=x11.");
    }
    if (x11If() && modeAllowsX11()) {
        for (const auto& l : x11If()->capabilities().limitations) {
            if (!m_caps.limitations.contains(l)) m_caps.limitations << l;
        }
    }
    if (!m_caps.canInject) {
        m_caps.limitations << QStringLiteral("No active injection backend available for current mode/state.");
    }

    if (m_caps.statusMessage != m_lastEmittedStatus) {
        m_lastEmittedStatus = m_caps.statusMessage;
        emit backendStatusChanged(m_caps.statusMessage);
    }

    // The UI mirrors lock state only while X11 is active. Tell it to re-read when that changes.
    if (activeChanged && m_active == Active::X11) emit lockStatesChanged();
}

void CompositeBackend::onPortalStateChanged(const QString& /*stateText*/) {
    // Session::Closed or denial/unavailable/authorized -> re-evaluate active backend (fallback to X11 as applicable)
    updateActiveAndStatus(QStringLiteral("portal-state"));
    // Always emit on portal state transitions so UI status refreshes even if text dedupe would skip.
    if (!m_caps.statusMessage.isEmpty()) {
        m_lastEmittedStatus = m_caps.statusMessage;
        emit backendStatusChanged(m_caps.statusMessage);
    }
}

BackendCapabilities CompositeBackend::probe() {
    // Open the X connection only when the mode can actually use it. On Wayland auto (portal
    // only) this avoids touching Xwayland and avoids X11 limitations in the status.
    if (x11If() && modeAllowsX11()) x11If()->probe();
    if (m_portal && modeAllowsPortal()) m_portal->probe();
    updateActiveAndStatus(QStringLiteral("probe"));
    return m_caps;
}

void CompositeBackend::startAsync() {
    // Auto on Wayland = portal only, so request the portal session in the background.
    // Auto on X11 = X11 only, so do not trigger a portal prompt. Explicit "wayland" mode
    // requests the portal on any session (the user asked for it).
    if (m_portal && modeAllowsPortal()) {
        if (modeString() == QLatin1String("wayland") || isWaylandSession()) {
            m_portal->requestSession();
        }
    }
    updateActiveAndStatus(QStringLiteral("startAsync"));
}

void CompositeBackend::applyWindowHints(uintptr_t nativeWindowId) {
    // Apply hints via X11 backend when relevant (no-op if not applicable). No window flag changes.
    if (x11If()) x11If()->applyWindowHints(nativeWindowId);
}

InjectionResult CompositeBackend::keyPressed(const KeyAction& key) {
    auto* ab = activeBackend();
    if (!ab) return InjectionResult{false, false, QStringLiteral("No active injection backend")};
    const InjectionResult result = ab->keyPressed(key);
    // Bind the release to the backend that actually handled the press. Failed presses are not
    // recorded, so their release cannot be injected into a different backend by mistake.
    if (result.ok) m_presses.record(key, ab);
    return result;
}

InjectionResult CompositeBackend::keyReleased(const KeyAction& key) {
    InjectionResult result;
    if (m_presses.release(key.keyId, &result)) return result;
    // No recorded press (for example a release delivered after releaseAll()): do not send an
    // orphan release to whatever backend happens to be active now.
    return InjectionResult{true, false, QString()};
}

void CompositeBackend::setLogicalState(const osk::layout::LogicalState& state) {
    // Both backends may act between presses, so keep both in sync; the release router uses
    // the recorded press binding, not the active mode.
    if (x11If()) x11If()->setLogicalState(state);
    if (m_portal) m_portal->setLogicalState(state);
}

void CompositeBackend::releaseAllModifiers() {
    // Release on active backend (and portal if it might hold) to be safe.
    if (m_portal) m_portal->releaseAllModifiers();
    if (x11If()) x11If()->releaseAllModifiers();
}

void CompositeBackend::releaseAll() {
    // Every recorded press goes back to the backend that handled it. Then clear any
    // backend-internal held state that has no router record (safety net).
    m_presses.releaseAll();
    if (m_portal) m_portal->releaseAll();
    if (x11If()) x11If()->releaseAll();
}

void CompositeBackend::shutdown() {
    releaseAll();
    if (m_portal) m_portal->shutdown();
    if (x11If()) x11If()->shutdown();
}

InjectionResult CompositeBackend::canProduce(const KeyAction& key) const {
    auto* ab = activeBackendForProduce();
    if (!ab) return InjectionResult{false, false, QStringLiteral("No active injection backend")};
    return ab->canProduce(key);
}

bool CompositeBackend::queryLockState(const QString& action, bool* active) {
    auto* ab = activeBackend();
    return ab && ab->queryLockState(action, active);
}

bool CompositeBackend::canRetry() const {
    return modeAllowsPortal() && m_portal && m_portal->canRetry();
}

void CompositeBackend::retry() {
    if (modeAllowsPortal() && m_portal) m_portal->retry();
}

} // namespace osk::backend
