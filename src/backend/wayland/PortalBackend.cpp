#include "backend/wayland/PortalBackend.h"

#include "settings/SettingsManager.h"

#include <QCoreApplication>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusObjectPath>
#include <QRandomGenerator>
#include <QVariant>
#include <QtGlobal>

#include <cstdio>

namespace osk::backend::wayland {

namespace {

bool debugBackendEnabled() {
    static const bool enabled = qEnvironmentVariableIntValue("OSK_DEBUG_BACKEND") == 1
        || qEnvironmentVariableIntValue("OSK_DEBUG_KEYS") == 1;
    return enabled;
}

} // namespace

namespace {

constexpr auto kPortalService = "org.freedesktop.portal.Desktop";
constexpr auto kPortalPath = "/org/freedesktop/portal/desktop";
constexpr auto kRemoteDesktopIface = "org.freedesktop.portal.RemoteDesktop";
constexpr auto kSessionIface = "org.freedesktop.portal.Session";
constexpr auto kRequestIface = "org.freedesktop.portal.Request";
constexpr uint32_t kKeyboardDevice = 1u;

// X11 keysyms (from X11/keysymdef.h values) for NotifyKeyboardKeysym (no X11 headers here)
constexpr int XK_space        = 0x0020;
constexpr int XK_Return       = 0xff0d;
constexpr int XK_BackSpace    = 0xff08;
constexpr int XK_Tab          = 0xff09;
constexpr int XK_Escape       = 0xff1b;
constexpr int XK_Shift_L      = 0xffe1;
constexpr int XK_Shift_R      = 0xffe2;
constexpr int XK_Control_L    = 0xffe3;
constexpr int XK_Control_R    = 0xffe4;
constexpr int XK_Alt_L        = 0xffe9;
constexpr int XK_Alt_R        = 0xffea;
constexpr int XK_Super_L      = 0xffeb;
constexpr int XK_Super_R      = 0xffec;
constexpr int XK_Caps_Lock    = 0xffe5;
constexpr int XK_Menu         = 0xff67;
constexpr int XK_Print        = 0xff61;
constexpr int XK_Scroll_Lock  = 0xff14;
constexpr int XK_Pause        = 0xff13;
constexpr int XK_Insert       = 0xff63;
constexpr int XK_Delete       = 0xffff;
constexpr int XK_Home         = 0xff50;
constexpr int XK_End          = 0xff57;
constexpr int XK_Prior        = 0xff55; // Page Up
constexpr int XK_Next         = 0xff56; // Page Down
constexpr int XK_Up           = 0xff52;
constexpr int XK_Down         = 0xff54;
constexpr int XK_Left         = 0xff51;
constexpr int XK_Right        = 0xff53;
constexpr int XK_F1           = 0xffbe;
constexpr int XK_F2           = 0xffbf;
constexpr int XK_F3           = 0xffc0;
constexpr int XK_F4           = 0xffc1;
constexpr int XK_F5           = 0xffc2;
constexpr int XK_F6           = 0xffc3;
constexpr int XK_F7           = 0xffc4;
constexpr int XK_F8           = 0xffc5;
constexpr int XK_F9           = 0xffc6;
constexpr int XK_F10          = 0xffc7;
constexpr int XK_F11          = 0xffc8;
constexpr int XK_F12          = 0xffc9;

bool isLetterLabel(const QString& label) {
    return label.size() == 1 && label.at(0).isLetter() && label.at(0).unicode() >= 'A' && label.at(0).unicode() <= 'Z';
}

int keysymForAction(const QString& action) {
    const QByteArray a = action.toLatin1();
    if (a == "Return") return XK_Return;
    if (a == "BackSpace") return XK_BackSpace;
    if (a == "Tab") return XK_Tab;
    if (a == "Escape") return XK_Escape;
    if (a == "space" || a == "Space") return XK_space;
    if (a == "Shift_L") return XK_Shift_L;
    if (a == "Shift_R") return XK_Shift_R;
    if (a == "Control_L") return XK_Control_L;
    if (a == "Control_R") return XK_Control_R;
    if (a == "Alt_L") return XK_Alt_L;
    if (a == "Alt_R") return XK_Alt_R;
    if (a == "Super_L") return XK_Super_L;
    if (a == "Super_R") return XK_Super_R;
    if (a == "Caps_Lock") return XK_Caps_Lock;
    if (a == "Menu") return XK_Menu;
    if (a == "Print") return XK_Print;
    if (a == "Scroll_Lock") return XK_Scroll_Lock;
    if (a == "Pause") return XK_Pause;
    if (a == "F1") return XK_F1;
    if (a == "F2") return XK_F2;
    if (a == "F3") return XK_F3;
    if (a == "F4") return XK_F4;
    if (a == "F5") return XK_F5;
    if (a == "F6") return XK_F6;
    if (a == "F7") return XK_F7;
    if (a == "F8") return XK_F8;
    if (a == "F9") return XK_F9;
    if (a == "F10") return XK_F10;
    if (a == "F11") return XK_F11;
    if (a == "F12") return XK_F12;
    if (a == "Insert") return XK_Insert;
    if (a == "Delete") return XK_Delete;
    if (a == "Home") return XK_Home;
    if (a == "End") return XK_End;
    if (a == "Prior") return XK_Prior;
    if (a == "Next") return XK_Next;
    if (a == "Up") return XK_Up;
    if (a == "Down") return XK_Down;
    if (a == "Left") return XK_Left;
    if (a == "Right") return XK_Right;
    return 0;
}

bool isSecretField(const QString& key) {
    const QString k = key.toLower();
    return k.contains(QStringLiteral("token")) || k.contains(QStringLiteral("secret"))
        || k.contains(QStringLiteral("password"));
}

QString resultsSummary(const QVariantMap& results) {
    QStringList parts;
    for (auto it = results.cbegin(); it != results.cend(); ++it) {
        QString v;
        if (isSecretField(it.key())) {
            v = QStringLiteral("<redacted>");
        } else {
            const QVariant& val = it.value();
            if (val.canConvert<QDBusObjectPath>()) v = val.value<QDBusObjectPath>().path();
            else v = val.toString();
        }
        parts << QStringLiteral("%1=%2").arg(it.key(), v);
    }
    return parts.join(QStringLiteral(", "));
}

} // namespace

PortalBackend::PortalBackend(osk::settings::SettingsManager* settings, QObject* parent)
    : QObject(parent), m_settings(settings) {
    m_caps.backendName = QStringLiteral("Wayland portal (RemoteDesktop)");
    updateCaps();
}

PortalBackend::~PortalBackend() {
    shutdown();
}

void PortalBackend::updateCaps() {
    // Capability reflects session authorization for injection.
    m_caps.limitations.clear();
    m_caps.supportsFocusPreservationHint = false; // WM/compositor dependent; not controllable here
    m_caps.canCheckActiveLayout = false; // keysym delivery; active layout mapping handled by compositor/backend (unverified per key)

    switch (m_state) {
    case PortalState::Idle:
        m_caps.canInject = false;
        m_caps.statusMessage = QStringLiteral("Portal: idle");
        m_caps.limitations << QStringLiteral("Wayland portal session not requested yet");
        break;
    case PortalState::WaitingPermission:
        m_caps.canInject = false;
        m_caps.statusMessage = QStringLiteral("Portal: waiting for permission");
        m_caps.limitations << QStringLiteral("Awaiting RemoteDesktop authorization (user consent)");
        break;
    case PortalState::Authorized:
        m_caps.canInject = true;
        m_caps.statusMessage = QStringLiteral("Portal: authorized (RemoteDesktop, NotifyKeyboardKeysym)");
        m_caps.limitations << QStringLiteral("Native Wayland injection via RemoteDesktop portal; behavior depends on compositor/target (user-verified for basic keysym on KDE Plasma 6.8.3 in spike).");
        m_caps.limitations << QStringLiteral("Characters/symbols not representable as supported keysyms are reported unsupported (no remapping).");
        break;
    case PortalState::Denied:
        m_caps.canInject = false;
        m_caps.statusMessage = QStringLiteral("Portal: denied");
        m_caps.limitations << QStringLiteral("RemoteDesktop permission denied or cancelled");
        break;
    case PortalState::Unavailable:
        m_caps.canInject = false;
        m_caps.statusMessage = QStringLiteral("Portal: unavailable");
        m_caps.limitations << QStringLiteral("RemoteDesktop portal/session unavailable on this session");
        break;
    }
}

void PortalBackend::setState(PortalState s, const QString& detail) {
    if (m_state == s && detail.isEmpty()) return;
    m_state = s;
    updateCaps();
    QString text = m_caps.statusMessage;
    if (!detail.isEmpty()) text += QStringLiteral(" (%1)").arg(detail);
    if (debugBackendEnabled()) {
        std::fprintf(stderr, "[PortalBackend] state: %s\n", text.toUtf8().constData());
        std::fflush(stderr);
    }
    emit stateChanged(text);
}

void PortalBackend::failSetup(const QString& detail) {
    // A failed setup step must not leave a half-open session or a stale phase behind.
    closeSession();
    setState(PortalState::Unavailable, detail);
}

bool PortalBackend::canRetry() const {
    return m_state == PortalState::Denied || m_state == PortalState::Unavailable;
}

void PortalBackend::retry() {
    if (!canRetry()) return;
    // Start a completely fresh flow. A previous failed subscription or session is dropped.
    m_tokenRetryUsed = false;
    closeSession();
    requestSession();
}

BackendCapabilities PortalBackend::probe() {
    // Synchronous probe limited to interface presence; session authorization is async.
    if (!QDBusConnection::sessionBus().isConnected()) {
        setState(PortalState::Unavailable, QStringLiteral("no session bus"));
        return m_caps;
    }
    QDBusInterface portal(kPortalService, kPortalPath, kRemoteDesktopIface, QDBusConnection::sessionBus());
    if (!portal.isValid()) {
        setState(PortalState::Unavailable, QStringLiteral("RemoteDesktop interface missing"));
        return m_caps;
    }
    // Interface present; keep current state (idle/waiting/authorized etc.) but note availability.
    if (m_state == PortalState::Idle) {
        m_caps.limitations.clear();
        m_caps.canInject = false;
        m_caps.backendName = QStringLiteral("Wayland portal (RemoteDesktop)");
        m_caps.statusMessage = QStringLiteral("Portal: available (session not started)");
        m_caps.limitations << QStringLiteral("RemoteDesktop interface present; user authorization required");
    }
    return m_caps;
}

QString PortalBackend::senderToken() const {
    QString s = QDBusConnection::sessionBus().baseService();
    if (s.startsWith(':')) s.remove(0, 1);
    s.replace('.', '_');
    return s;
}

QString PortalBackend::makeToken(const char* prefix) const {
    const quint32 r = QRandomGenerator::global()->generate();
    return QString::fromLatin1(prefix) + QStringLiteral("_%1").arg(r, 8, 16, QLatin1Char('0'));
}

QString PortalBackend::requestPathFor(const QString& token) const {
    return QStringLiteral("/org/freedesktop/portal/desktop/request/%1/%2").arg(senderToken(), token);
}

QString PortalBackend::sessionPathFor(const QString& token) const {
    return QStringLiteral("/org/freedesktop/portal/desktop/session/%1/%2").arg(senderToken(), token);
}

void PortalBackend::requestSession() {
    if (m_state == PortalState::WaitingPermission || m_state == PortalState::Authorized) return;

    m_tokenRetryUsed = false;
    if (!QDBusConnection::sessionBus().isConnected()) {
        setState(PortalState::Unavailable, QStringLiteral("no session bus"));
        return;
    }
    if (m_portal) { delete m_portal; m_portal = nullptr; }
    m_portal = new QDBusInterface(kPortalService, kPortalPath, kRemoteDesktopIface,
                                  QDBusConnection::sessionBus(), this);
    if (!m_portal->isValid()) {
        setState(PortalState::Unavailable, QStringLiteral("RemoteDesktop interface invalid"));
        return;
    }

    m_sessionClosedSeen = false;
    m_sessionHandle.clear();
    setState(PortalState::WaitingPermission);
    startCreateSession();
}

void PortalBackend::startCreateSession() {
    m_sessionToken = makeToken("osk_sess");
    m_reqToken = makeToken("osk_req");
    m_expectedRequest = requestPathFor(m_reqToken);
    m_expectedSession = sessionPathFor(m_sessionToken);
    QVariantMap opts;
    opts.insert(QStringLiteral("handle_token"), m_reqToken);
    opts.insert(QStringLiteral("session_handle_token"), m_sessionToken);
    m_phase = Phase::CreateSession;
    if (!subscribeRequestResponse(m_expectedRequest)) {
        setState(PortalState::Unavailable, QStringLiteral("cannot subscribe to request response"));
        m_phase = Phase::None;
        return;
    }
if (debugBackendEnabled()) {
    std::fprintf(stderr, "[PortalBackend] CALL CreateSession expectedRequest=%s expectedSession=%s\n",
                 m_expectedRequest.toUtf8().constData(), m_expectedSession.toUtf8().constData());
    std::fflush(stderr);
}
    // Bounded setup call: a hung portal must not block forever. The consent prompt in Start
    // keeps a generous bound because the user decides how long it stays open.
    m_portal->setTimeout(10000);
    QDBusMessage reply = m_portal->call(QStringLiteral("CreateSession"), opts);
    if (reply.type() == QDBusMessage::ErrorMessage) {
if (debugBackendEnabled()) {
    std::fprintf(stderr, "[PortalBackend] CreateSession error: %s %s\n",
                 reply.errorName().toUtf8().constData(), reply.errorMessage().toUtf8().constData());
    std::fflush(stderr);
}
        failSetup(QStringLiteral("CreateSession failed"));
    }
}

void PortalBackend::startSelectDevices() {
    m_reqToken = makeToken("osk_req");
    m_expectedRequest = requestPathFor(m_reqToken);
    QVariantMap opts;
    opts.insert(QStringLiteral("handle_token"), m_reqToken);
    opts.insert(QStringLiteral("types"), QVariant::fromValue(uint32_t(kKeyboardDevice)));
    m_persistModeUsed = 2;
    opts.insert(QStringLiteral("persist_mode"), QVariant::fromValue(uint32_t(m_persistModeUsed)));
    const QString restore = m_settings ? m_settings->loadPortalRestoreToken() : QString();
    m_restoreTokenWasProvided = !restore.isEmpty();
    if (!restore.isEmpty()) {
        opts.insert(QStringLiteral("restore_token"), restore);
        if (debugBackendEnabled()) {
            std::fprintf(stderr, "[PortalBackend] SelectDevices: using stored restore token\n");
            std::fflush(stderr);
        }
    } else {
        if (debugBackendEnabled()) {
            std::fprintf(stderr, "[PortalBackend] SelectDevices: no stored restore_token, persist_mode=2 requested\n");
            std::fflush(stderr);
        }
    }
    m_phase = Phase::SelectDevices;
    if (!subscribeRequestResponse(m_expectedRequest)) {
        setState(PortalState::Unavailable, QStringLiteral("cannot subscribe to request response"));
        m_phase = Phase::None;
        return;
    }
    if (debugBackendEnabled()) {
        std::fprintf(stderr, "[PortalBackend] CALL SelectDevices session=%s types=1 persist_mode=2 expectedRequest=%s\n",
                     m_sessionHandle.toUtf8().constData(), m_expectedRequest.toUtf8().constData());
        std::fflush(stderr);
    }
    m_portal->setTimeout(10000);
    QDBusMessage reply = m_portal->call(QStringLiteral("SelectDevices"), QDBusObjectPath(m_sessionHandle), opts);
    if (reply.type() == QDBusMessage::ErrorMessage) {
if (debugBackendEnabled()) {
    std::fprintf(stderr, "[PortalBackend] SelectDevices error: %s %s\n",
                 reply.errorName().toUtf8().constData(), reply.errorMessage().toUtf8().constData());
    std::fflush(stderr);
}
        failSetup(QStringLiteral("SelectDevices failed"));
    }
}

void PortalBackend::startStartSession() {
    m_reqToken = makeToken("osk_req");
    m_expectedRequest = requestPathFor(m_reqToken);
    QVariantMap opts;
    opts.insert(QStringLiteral("handle_token"), m_reqToken);
    const QString parentWindow;
    m_phase = Phase::Start;
    if (!subscribeRequestResponse(m_expectedRequest)) {
        setState(PortalState::Unavailable, QStringLiteral("cannot subscribe to request response"));
        m_phase = Phase::None;
        return;
    }
if (debugBackendEnabled()) {
    std::fprintf(stderr, "[PortalBackend] CALL Start session=%s expectedRequest=%s (permission prompt may appear)\n",
                 m_sessionHandle.toUtf8().constData(), m_expectedRequest.toUtf8().constData());
    std::fflush(stderr);
}
    m_portal->setTimeout(600000);
    QDBusMessage reply = m_portal->call(QStringLiteral("Start"), QDBusObjectPath(m_sessionHandle), parentWindow, opts);
    if (reply.type() == QDBusMessage::ErrorMessage) {
if (debugBackendEnabled()) {
    std::fprintf(stderr, "[PortalBackend] Start error: %s %s\n",
                 reply.errorName().toUtf8().constData(), reply.errorMessage().toUtf8().constData());
    std::fflush(stderr);
}
        failSetup(QStringLiteral("Start failed"));
    }
}

bool PortalBackend::subscribeRequestResponse(const QString& requestPath) {
    if (requestPath.isEmpty()) return false;
    QDBusConnection bus = QDBusConnection::sessionBus();
    if (requestPath != m_subscribedRequestPath && !m_subscribedRequestPath.isEmpty()) {
        bus.disconnect(kPortalService, m_subscribedRequestPath, kRequestIface,
                       QStringLiteral("Response"), this, SLOT(onRequestResponse(uint,QVariantMap)));
    }
    const bool ok = bus.connect(kPortalService, requestPath, kRequestIface,
                                QStringLiteral("Response"), this, SLOT(onRequestResponse(uint,QVariantMap)));
    if (debugBackendEnabled()) {
        std::fprintf(stderr, "[PortalBackend] subscribe Request::Response path=%s result=%s\n",
                     requestPath.toUtf8().constData(), ok ? "ok" : "failed");
        std::fflush(stderr);
    }
    m_subscribedRequestPath = ok ? requestPath : QString();
    return ok;
}

void PortalBackend::subscribeSessionClosed() {
    if (m_sessionHandle.isEmpty()) return;
    const bool ok = QDBusConnection::sessionBus().connect(
        kPortalService, m_sessionHandle, kSessionIface, QStringLiteral("Closed"),
        this, SLOT(onSessionClosed(QVariantMap)));
if (debugBackendEnabled()) {
    std::fprintf(stderr, "[PortalBackend] subscribe Session::Closed on %s result=%s\n",
                 m_sessionHandle.toUtf8().constData(), ok ? "ok" : "failed");
    std::fflush(stderr);
}
}

void PortalBackend::onRequestResponse(uint response, const QVariantMap& results) {
if (debugBackendEnabled()) {
    std::fprintf(stderr, "[PortalBackend] Request::Response response=%u results={%s} phase=%d\n",
                 response, resultsSummary(results).toUtf8().constData(), int(m_phase));
    std::fflush(stderr);
}

    if (response != 0) {
        const bool cancelled = (response == 1);
        const bool retryWithoutToken = !cancelled && m_phase == Phase::Start
            && m_restoreTokenWasProvided && !m_tokenRetryUsed && m_settings;
        if (retryWithoutToken) {
            // A stored grant was rejected. Remove it and try once more without a token, so the
            // user gets a fresh prompt instead of a permanent dead end.
            m_tokenRetryUsed = true;
            m_settings->clearPortalRestoreToken();
            closeSession();
            setState(PortalState::WaitingPermission, QStringLiteral("stored permission rejected; retrying"));
            startCreateSession();
            return;
        }
        // Any other end: drop the session and phase so a retry starts clean.
        closeSession();
        setState(cancelled ? PortalState::Denied : PortalState::Unavailable,
                 cancelled ? QStringLiteral("cancelled") : QStringLiteral("request ended"));
        return;
    }

    switch (m_phase) {
    case Phase::CreateSession: {
        QString sh = results.value(QStringLiteral("session_handle")).toString();
        if (sh.isEmpty()) sh = results.value(QStringLiteral("session_handle")).value<QDBusObjectPath>().path();
        if (sh.isEmpty()) {
            setState(PortalState::Unavailable, QStringLiteral("no session_handle"));
            m_phase = Phase::None;
            return;
        }
        m_sessionHandle = sh;
        subscribeSessionClosed();
        startSelectDevices();
        break;
    }
    case Phase::SelectDevices:
        startStartSession();
        break;
    case Phase::Start: {
        const uint devices = results.value(QStringLiteral("devices")).toUInt();
        const bool hasRestore = results.contains(QStringLiteral("restore_token"));
        const QString restoreToken = results.value(QStringLiteral("restore_token")).toString();
if (debugBackendEnabled()) {
    std::fprintf(stderr, "[PortalBackend] Start result devices=%u keyboard=%s restore_token_present=%s restore_token_len=%lld restore_token_provided=%s persist_mode=%d\n",
                 devices, (devices & kKeyboardDevice) ? "yes" : "no",
                 hasRestore ? "yes" : "no", static_cast<long long>(restoreToken.size()),
                 m_restoreTokenWasProvided ? "yes" : "no", m_persistModeUsed);
    std::fflush(stderr);
}
        if (hasRestore && m_settings && !restoreToken.isEmpty()) {
            m_settings->savePortalRestoreToken(restoreToken);
if (debugBackendEnabled()) {
    std::fprintf(stderr, "[PortalBackend] stored restore_token (persist/skip-on-next-launch behavior on KDE 6.8.3: to be observed)\n");
    std::fflush(stderr);
}
        } else {
if (debugBackendEnabled()) {
    std::fprintf(stderr, "[PortalBackend] no restore_token stored (dialog likely required each launch on this setup; unverified until retest)\n");
    std::fflush(stderr);
}
        }
        if ((devices & kKeyboardDevice) == 0) {
            setState(PortalState::Denied, QStringLiteral("keyboard not granted"));
            m_phase = Phase::None;
            return;
        }
        m_phase = Phase::Done;
        setState(PortalState::Authorized);
        break;
    }
    default:
        break;
    }
}

void PortalBackend::onSessionClosed(const QVariantMap& details) {
    m_sessionClosedSeen = true;
if (debugBackendEnabled()) {
    std::fprintf(stderr, "[PortalBackend] Session::Closed details={%s}\n", resultsSummary(details).toUtf8().constData());
    std::fflush(stderr);
}
    releaseAllModifiers();
    m_sessionHandle.clear();
    m_phase = Phase::None;
    if (m_state == PortalState::Authorized || m_state == PortalState::WaitingPermission) {
        setState(PortalState::Unavailable, QStringLiteral("session closed"));
    }
}

bool PortalBackend::isStickyModifierAction(const QString& action) const {
    return action == QLatin1String("Shift_L") || action == QLatin1String("Shift_R") ||
           action == QLatin1String("Control_L") || action == QLatin1String("Control_R") ||
           action == QLatin1String("Alt_L") || action == QLatin1String("Alt_R") ||
           action == QLatin1String("Super_L") || action == QLatin1String("Super_R");
}

bool PortalBackend::isCapsAffectedLetter(const KeyAction& key) const {
    if (key.kind != QLatin1String("char")) return false;
    if (!key.isLetter) return false;
    if (!key.secondaryLabel.isEmpty()) return false;
    return !key.label.isEmpty() && key.label.at(0).isLetter();
}

PortalBackend::Mapping PortalBackend::resolveKey(const KeyAction& key) const {
    Mapping m;
    if (m_state != PortalState::Authorized || !m_portal) {
        m.reason = QStringLiteral("Portal session not authorized");
        return m;
    }

    if (key.kind == QStringLiteral("modifier") || key.kind == QStringLiteral("lock")) {
        const int ks = keysymForAction(key.action);
        if (ks == 0) {
            m.unsupported = true;
            m.reason = QStringLiteral("Unsupported modifier/lock: %1").arg(key.action);
            return m;
        }
        m.valid = true;
        m.keysym = ks;
        const bool isSticky = (ks == XK_Shift_L || ks == XK_Shift_R || ks == XK_Control_L || ks == XK_Control_R ||
                               ks == XK_Alt_L || ks == XK_Alt_R || ks == XK_Super_L || ks == XK_Super_R);
        m.isModifierKey = isSticky;
        m.isLockKey = (ks == XK_Caps_Lock || (!isSticky && key.kind == QStringLiteral("lock")));
        return m;
    }

    if (key.kind == QStringLiteral("action") || key.kind == QStringLiteral("navigation")) {
        const int ks = keysymForAction(key.action);
        if (ks == 0) {
            m.unsupported = true;
            m.reason = QStringLiteral("Action/navigation not supported: %1").arg(key.action);
            return m;
        }
        m.valid = true;
        m.keysym = ks;
        return m;
    }

    if (key.kind == QStringLiteral("char")) {
        QString base = key.symbol.isEmpty() ? key.label : key.symbol;
        if (base.isEmpty() && key.action == QStringLiteral("space")) base = QStringLiteral(" ");
        QString toType = base;
        const bool letter = isLetterLabel(key.label) || (key.label.size() == 1 && key.label.at(0).isLetter());
        const bool hasSecondary = !key.secondaryLabel.isEmpty();
        if (letter && !hasSecondary) {
            // Caps affects letters only; Shift+Caps -> lowercase.
            const bool upper = (m_shiftActive != m_capsLockActive);
            QChar c = base.at(0).isLetter() ? base.at(0) : key.label.at(0);
            c = upper ? c.toUpper() : c.toLower();
            toType = QString(c);
        } else if (hasSecondary) {
            toType = m_shiftActive ? key.secondaryLabel : base;
            if (toType.isEmpty()) toType = base;
        } else {
            toType = base;
        }
        if (toType.isEmpty()) {
            m.unsupported = true;
            m.reason = QStringLiteral("No symbol to type for key '%1'").arg(key.keyId);
            return m;
        }
        int ks = 0;
        if (toType == QStringLiteral(" ")) {
            ks = XK_space;
        } else if (toType.size() == 1) {
            const uint ucs = toType.at(0).unicode();
            if (ucs >= 0x20 && ucs <= 0x7e) ks = static_cast<int>(ucs);
            else if (ucs >= 0xa0 && ucs <= 0xff) ks = static_cast<int>(ucs);
            else ks = static_cast<int>(0x01000000u | ucs);
        } else {
            m.unsupported = true;
            m.reason = QStringLiteral("Multi-character symbol not supported for key '%1'").arg(key.keyId);
            return m;
        }
        m.valid = true;
        m.keysym = ks;
        return m;
    }

    m.unsupported = true;
    m.reason = QStringLiteral("Key kind not handled: %1").arg(key.kind);
    return m;
}

InjectionResult PortalBackend::canProduce(const KeyAction& key) const {
    if (m_state != PortalState::Authorized) {
        return InjectionResult{false, false, QStringLiteral("Portal not authorized: %1").arg(m_caps.statusMessage)};
    }
    if (key.kind == QStringLiteral("modifier") && isStickyModifierAction(key.action)) {
        return InjectionResult{true, false, QStringLiteral("Sticky modifier handled as state/bracketing (no tap injection)")};
    }
    const Mapping m = resolveKey(key);
    if (m.valid) return InjectionResult{true, false, QString()};
    if (m.unsupported) return InjectionResult{false, true, m.reason};
    return InjectionResult{false, false, m.reason.isEmpty() ? QStringLiteral("Cannot produce key") : m.reason};
}

InjectionResult PortalBackend::sendKeysym(int keysym, uint state) const {
    if (m_state != PortalState::Authorized || !m_portal || m_sessionHandle.isEmpty()) {
        if (debugBackendEnabled()) {
            if (debugBackendEnabled()) {
                std::fprintf(stderr, "[PortalBackend] NotifyKeyboardKeysym keysym=0x%x state=%u reply=error:not-authorized\n",
                             keysym, state);
                std::fflush(stderr);
            }
        }
        return InjectionResult{false, false, QStringLiteral("Portal session not authorized")};
    }
    QVariantMap opts;
    QDBusMessage reply = m_portal->call(QStringLiteral("NotifyKeyboardKeysym"),
                                        QDBusObjectPath(m_sessionHandle), opts, keysym, state);
    if (reply.type() == QDBusMessage::ErrorMessage) {
        if (debugBackendEnabled()) {
            if (debugBackendEnabled()) {
                std::fprintf(stderr, "[PortalBackend] NotifyKeyboardKeysym keysym=0x%x state=%u reply=error:%s %s\n",
                             keysym, state, reply.errorName().toUtf8().constData(), reply.errorMessage().toUtf8().constData());
                std::fflush(stderr);
            }
        }
        return InjectionResult{false, false, QStringLiteral("%1: %2").arg(reply.errorName(), reply.errorMessage())};
    }
    if (debugBackendEnabled()) {
        if (debugBackendEnabled()) {
            std::fprintf(stderr, "[PortalBackend] NotifyKeyboardKeysym keysym=0x%x state=%u reply=ok\n", keysym, state);
            std::fflush(stderr);
        }
    }
    return InjectionResult{true, false, QStringLiteral("ok")};
}

void PortalBackend::applyModifierBracketForPress(const KeyAction& key) {
    if (key.kind == QStringLiteral("modifier") || key.kind == QStringLiteral("lock")) return;

    // Caps is app-internal state for portal: do not rely on system Caps Lock.
    // Letters: uppercase = Caps XOR Shift. When uppercase is needed for a letter,
    // press real Shift_L around it (same bracket path as working sticky Shift).
    // When Caps and Shift are both active, suppress Shift for the letter (lowercase).
    // Caps affects letters only (never digits/punctuation/other keys).
    bool needShift = m_shiftActive;
    if (isCapsAffectedLetter(key)) {
        needShift = (m_shiftActive != m_capsLockActive);
    }
    if (needShift && !m_shiftPhysDown) {
        m_shiftBracketKeysym = XK_Shift_L;
        if (sendKeysym(m_shiftBracketKeysym, 1u).ok) m_shiftPhysDown = true;
    }
    if (m_ctrlActive && !m_ctrlPhysDown) {
        m_ctrlBracketKeysym = XK_Control_L;
        if (sendKeysym(m_ctrlBracketKeysym, 1u).ok) m_ctrlPhysDown = true;
    }
    if (m_altActive && !m_altPhysDown) {
        m_altBracketKeysym = XK_Alt_L;
        if (sendKeysym(m_altBracketKeysym, 1u).ok) m_altPhysDown = true;
    }
    if (m_superActive && !m_superPhysDown) {
        m_superBracketKeysym = XK_Super_L;
        if (sendKeysym(m_superBracketKeysym, 1u).ok) m_superPhysDown = true;
    }
}

void PortalBackend::applyModifierBracketForRelease(const KeyAction& key) {
    if (key.kind == QStringLiteral("modifier") || key.kind == QStringLiteral("lock")) return;

    // Release brackets owned for this key (reverse order). Shift bracket is released
    // only if it was physically pressed for this key (covers Caps-driven letter case).
    if (m_superPhysDown && m_superBracketKeysym != 0) { sendKeysym(m_superBracketKeysym, 0u); m_superPhysDown = false; m_superBracketKeysym = 0; }
    if (m_altPhysDown && m_altBracketKeysym != 0) { sendKeysym(m_altBracketKeysym, 0u); m_altPhysDown = false; m_altBracketKeysym = 0; }
    if (m_ctrlPhysDown && m_ctrlBracketKeysym != 0) { sendKeysym(m_ctrlBracketKeysym, 0u); m_ctrlPhysDown = false; m_ctrlBracketKeysym = 0; }
    if (m_shiftPhysDown && m_shiftBracketKeysym != 0) { sendKeysym(m_shiftBracketKeysym, 0u); m_shiftPhysDown = false; m_shiftBracketKeysym = 0; }
}

void PortalBackend::releaseAllModifiers() {
    if (m_state != PortalState::Authorized || m_sessionHandle.isEmpty()) {
        m_shiftPhysDown = m_ctrlPhysDown = m_altPhysDown = m_superPhysDown = false;
        m_shiftBracketKeysym = m_ctrlBracketKeysym = m_altBracketKeysym = m_superBracketKeysym = 0;
        return;
    }
    if (m_superPhysDown && m_superBracketKeysym != 0) sendKeysym(m_superBracketKeysym, 0u);
    if (m_altPhysDown && m_altBracketKeysym != 0) sendKeysym(m_altBracketKeysym, 0u);
    if (m_ctrlPhysDown && m_ctrlBracketKeysym != 0) sendKeysym(m_ctrlBracketKeysym, 0u);
    if (m_shiftPhysDown && m_shiftBracketKeysym != 0) sendKeysym(m_shiftBracketKeysym, 0u);
    m_shiftPhysDown = m_ctrlPhysDown = m_altPhysDown = m_superPhysDown = false;
    m_shiftBracketKeysym = m_ctrlBracketKeysym = m_altBracketKeysym = m_superBracketKeysym = 0;
}

void PortalBackend::closeSession() {
    if (!m_sessionHandle.isEmpty() && !m_sessionClosedSeen) {
if (debugBackendEnabled()) {
    std::fprintf(stderr, "[PortalBackend] CALL Session.Close session=%s\n", m_sessionHandle.toUtf8().constData());
    std::fflush(stderr);
}
        QDBusMessage msg = QDBusMessage::createMethodCall(kPortalService, m_sessionHandle, kSessionIface, QStringLiteral("Close"));
        QDBusConnection::sessionBus().call(msg);
        m_sessionHandle.clear();
    } else {
        m_sessionHandle.clear();
    }
    m_phase = Phase::None;
}

void PortalBackend::shutdown() {
    releaseAllModifiers();
    if (!m_subscribedRequestPath.isEmpty()) {
        QDBusConnection::sessionBus().disconnect(
            kPortalService, m_subscribedRequestPath, kRequestIface,
            QStringLiteral("Response"), this, SLOT(onRequestResponse(uint,QVariantMap)));
        m_subscribedRequestPath.clear();
    }
    closeSession();
    // Do not destroy interface object during arbitrary teardown sequences beyond Qt parent ownership;
    // state becomes idle/unavailable for further use.
    if (m_state == PortalState::Authorized || m_state == PortalState::WaitingPermission) {
        m_state = PortalState::Idle;
        updateCaps();
    }
}

InjectionResult PortalBackend::keyPressed(const KeyAction& key) {
    if (key.kind == QStringLiteral("modifier") && isStickyModifierAction(key.action)) {
        const Mapping mm = resolveKey(key);
        if (debugBackendEnabled()) {
            if (debugBackendEnabled()) {
                std::fprintf(stderr, "keyevent backend=portal id=%s action=%s kind=%s state=press caps=%d shiftActive=%d keysym=0x%x reply=ok(no-tap,sticky)\n",
                             key.keyId.toUtf8().constData(), key.action.toUtf8().constData(), key.kind.toUtf8().constData(),
                             m_capsLockActive ? 1 : 0, m_shiftActive ? 1 : 0, mm.keysym);
                std::fflush(stderr);
            }
        }
        return InjectionResult{true, false, QString()};
    }
    // Caps Lock is app-internal state only: never send Caps_Lock (0xffe5) to portal.
    if (key.kind == QStringLiteral("lock") && key.action == QStringLiteral("Caps_Lock")) {
        if (debugBackendEnabled()) {
            if (debugBackendEnabled()) {
                std::fprintf(stderr, "keyevent backend=portal id=%s action=%s kind=%s state=press caps=%d shiftActive=%d keysym=0x%x reply=ok(internal,caps-state-only)\n",
                             key.keyId.toUtf8().constData(), key.action.toUtf8().constData(), key.kind.toUtf8().constData(),
                             m_capsLockActive ? 1 : 0, m_shiftActive ? 1 : 0, XK_Caps_Lock);
                std::fflush(stderr);
            }
        }
        return InjectionResult{true, false, QString()};
    }
    const Mapping m = resolveKey(key);
    if (m.unsupported) {
        if (debugBackendEnabled()) {
            if (debugBackendEnabled()) {
                std::fprintf(stderr, "keyevent backend=portal id=%s action=%s kind=%s state=press caps=%d shiftActive=%d keysym=0x%x reply=unsupported:%s\n",
                             key.keyId.toUtf8().constData(), key.action.toUtf8().constData(), key.kind.toUtf8().constData(),
                             m_capsLockActive ? 1 : 0, m_shiftActive ? 1 : 0, m.keysym, m.reason.toUtf8().constData());
                std::fflush(stderr);
            }
        }
        return InjectionResult{false, true, m.reason};
    }
    if (!m.valid) {
        if (debugBackendEnabled()) {
            if (debugBackendEnabled()) {
                std::fprintf(stderr, "keyevent backend=portal id=%s action=%s kind=%s state=press caps=%d shiftActive=%d keysym=0x%x reply=error:%s\n",
                             key.keyId.toUtf8().constData(), key.action.toUtf8().constData(), key.kind.toUtf8().constData(),
                             m_capsLockActive ? 1 : 0, m_shiftActive ? 1 : 0, m.keysym, m.reason.toUtf8().constData());
                std::fflush(stderr);
            }
        }
        return InjectionResult{false, false, m.reason.isEmpty() ? QStringLiteral("Cannot resolve key") : m.reason};
    }
    applyModifierBracketForPress(key);
    const auto r = sendKeysym(m.keysym, 1u);
    if (debugBackendEnabled()) {
        if (debugBackendEnabled()) {
            std::fprintf(stderr, "keyevent backend=portal id=%s action=%s kind=%s state=press caps=%d shiftActive=%d keysym=0x%x reply=%s\n",
                         key.keyId.toUtf8().constData(), key.action.toUtf8().constData(), key.kind.toUtf8().constData(),
                         m_capsLockActive ? 1 : 0, m_shiftActive ? 1 : 0, m.keysym,
                         r.ok ? "ok" : (r.unsupported ? "unsupported" : r.message.toUtf8().constData()));
            std::fflush(stderr);
        }
    }
    return r;
}

InjectionResult PortalBackend::keyReleased(const KeyAction& key) {
    if (key.kind == QStringLiteral("modifier") && isStickyModifierAction(key.action)) {
        const Mapping mm = resolveKey(key);
        if (debugBackendEnabled()) {
            if (debugBackendEnabled()) {
                std::fprintf(stderr, "keyevent backend=portal id=%s action=%s kind=%s state=release caps=%d shiftActive=%d keysym=0x%x reply=ok(no-tap,sticky)\n",
                             key.keyId.toUtf8().constData(), key.action.toUtf8().constData(), key.kind.toUtf8().constData(),
                             m_capsLockActive ? 1 : 0, m_shiftActive ? 1 : 0, mm.keysym);
                std::fflush(stderr);
            }
        }
        return InjectionResult{true, false, QString()};
    }
    // Caps Lock is app-internal state only: never send Caps_Lock (0xffe5) to portal.
    if (key.kind == QStringLiteral("lock") && key.action == QStringLiteral("Caps_Lock")) {
        if (debugBackendEnabled()) {
            if (debugBackendEnabled()) {
                std::fprintf(stderr, "keyevent backend=portal id=%s action=%s kind=%s state=release caps=%d shiftActive=%d keysym=0x%x reply=ok(internal,caps-state-only)\n",
                             key.keyId.toUtf8().constData(), key.action.toUtf8().constData(), key.kind.toUtf8().constData(),
                             m_capsLockActive ? 1 : 0, m_shiftActive ? 1 : 0, XK_Caps_Lock);
                std::fflush(stderr);
            }
        }
        return InjectionResult{true, false, QString()};
    }
    const Mapping m = resolveKey(key);
    if (m.unsupported) {
        if (debugBackendEnabled()) {
            if (debugBackendEnabled()) {
                std::fprintf(stderr, "keyevent backend=portal id=%s action=%s kind=%s state=release caps=%d shiftActive=%d keysym=0x%x reply=unsupported:%s\n",
                             key.keyId.toUtf8().constData(), key.action.toUtf8().constData(), key.kind.toUtf8().constData(),
                             m_capsLockActive ? 1 : 0, m_shiftActive ? 1 : 0, m.keysym, m.reason.toUtf8().constData());
                std::fflush(stderr);
            }
        }
        return InjectionResult{false, true, m.reason};
    }
    if (!m.valid) {
        if (debugBackendEnabled()) {
            if (debugBackendEnabled()) {
                std::fprintf(stderr, "keyevent backend=portal id=%s action=%s kind=%s state=release caps=%d shiftActive=%d keysym=0x%x reply=error:%s\n",
                             key.keyId.toUtf8().constData(), key.action.toUtf8().constData(), key.kind.toUtf8().constData(),
                             m_capsLockActive ? 1 : 0, m_shiftActive ? 1 : 0, m.keysym, m.reason.toUtf8().constData());
                std::fflush(stderr);
            }
        }
        return InjectionResult{false, false, m.reason.isEmpty() ? QStringLiteral("Cannot resolve key") : m.reason};
    }
    const auto r = sendKeysym(m.keysym, 0u);
    if (debugBackendEnabled()) {
        if (debugBackendEnabled()) {
            std::fprintf(stderr, "keyevent backend=portal id=%s action=%s kind=%s state=release caps=%d shiftActive=%d keysym=0x%x reply=%s\n",
                         key.keyId.toUtf8().constData(), key.action.toUtf8().constData(), key.kind.toUtf8().constData(),
                         m_capsLockActive ? 1 : 0, m_shiftActive ? 1 : 0, m.keysym,
                         r.ok ? "ok" : (r.unsupported ? "unsupported" : r.message.toUtf8().constData()));
            std::fflush(stderr);
        }
    }
    applyModifierBracketForRelease(key);
    return r;
}

} // namespace osk::backend::wayland

