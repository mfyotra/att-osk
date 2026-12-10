#include <QtTest>

#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusReply>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QProcess>
#include <QTemporaryDir>

#include <cstdio>
#include <unistd.h>

#include "backend/wayland/PortalBackend.h"
#include "settings/SettingsManager.h"

using osk::backend::wayland::PortalBackend;
using osk::backend::wayland::PortalState;
using osk::settings::SettingsManager;

namespace {

constexpr auto kPortalService = "org.freedesktop.portal.Desktop";
constexpr auto kRestoreToken = "mock-restore-token-abc123";

// One scripted portal process per test. dbus-run-session provides a private bus.
class MockPortal {
public:
    explicit MockPortal(const QString& scenario) : m_scenario(scenario) {}

    ~MockPortal() { stop(); }

    bool start() {
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
        env.insert(QStringLiteral("MOCK_PORTAL_SCENARIO"), m_scenario);
        m_process.setProcessEnvironment(env);
        m_process.setProcessChannelMode(QProcess::MergedChannels);
#ifdef OSK_SOURCE_DIR
        const QString script = QDir(QStringLiteral(OSK_SOURCE_DIR))
                                   .filePath(QStringLiteral("tools/mock-portal.py"));
#else
        const QString script = QStringLiteral("tools/mock-portal.py");
#endif
        m_process.start(QStringLiteral("python3"), {script});
        if (!m_process.waitForStarted(5000)) return false;

        auto* iface = QDBusConnection::sessionBus().interface();
        if (!iface) return false;
        QElapsedTimer timer;
        timer.start();
        while (timer.elapsed() < 5000) {
            const QDBusReply<bool> reply = iface->isServiceRegistered(QString::fromLatin1(kPortalService));
            if (reply.isValid() && reply.value()) return true;
            QTest::qWait(20);
        }
        return false;
    }

    void stop() {
        if (m_process.state() == QProcess::NotRunning) return;
        m_process.terminate();
        if (!m_process.waitForFinished(2000)) {
            m_process.kill();
            m_process.waitForFinished(2000);
        }
        // Wait for the bus name to disappear so the next test starts clean.
        auto* iface = QDBusConnection::sessionBus().interface();
        QElapsedTimer timer;
        timer.start();
        while (iface && timer.elapsed() < 2000) {
            const QDBusReply<bool> reply = iface->isServiceRegistered(QString::fromLatin1(kPortalService));
            if (reply.isValid() && !reply.value()) break;
            QTest::qWait(20);
        }
    }

private:
    QString m_scenario;
    QProcess m_process;
};

bool waitForState(PortalBackend& backend, PortalState state, int timeoutMs = 5000) {
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < timeoutMs) {
        if (backend.state() == state) return true;
        QTest::qWait(20);
    }
    return backend.state() == state;
}

} // namespace

class PortalTest : public QObject {
    Q_OBJECT

private slots:
    void initTestCase();
    void happyPath();
    void denyThenRetry();
    void startErrorClosesSession();
    void staleResponseIgnored();
    void rejectedTokenClearedAndRetried();
    void sessionClosedFlagsUnavailable();
    void tokenNeverLogged();

private:
    QTemporaryDir m_configDir;
};

void PortalTest::initTestCase() {
    QVERIFY2(m_configDir.isValid(), "Could not create temporary config directory");
    qputenv("XDG_CONFIG_HOME", m_configDir.path().toUtf8());
    qputenv("OSK_DEBUG_BACKEND", "1");
}

void PortalTest::happyPath() {
    MockPortal mock(QStringLiteral("allow"));
    QVERIFY(mock.start());

    SettingsManager settings;
    PortalBackend backend(&settings);
    backend.requestSession();

    QVERIFY(waitForState(backend, PortalState::Authorized));
    QCOMPARE(settings.loadPortalRestoreToken(), QString::fromLatin1(kRestoreToken));
    QVERIFY(backend.capabilities().canInject);
}

void PortalTest::denyThenRetry() {
    MockPortal mock(QStringLiteral("denyThenRetry"));
    QVERIFY(mock.start());

    SettingsManager settings;
    PortalBackend backend(&settings);
    backend.requestSession();

    QVERIFY(waitForState(backend, PortalState::Denied));
    QVERIFY(backend.canRetry());

    backend.retry();
    QVERIFY(waitForState(backend, PortalState::Authorized));
}

void PortalTest::startErrorClosesSession() {
    MockPortal mock(QStringLiteral("startError"));
    QVERIFY(mock.start());

    SettingsManager settings;
    PortalBackend backend(&settings);
    backend.requestSession();

    QVERIFY(waitForState(backend, PortalState::Unavailable));
    QVERIFY(backend.canRetry());
    QVERIFY(!backend.isAuthorized());
}

void PortalTest::staleResponseIgnored() {
    MockPortal mock(QStringLiteral("staleResponse"));
    QVERIFY(mock.start());

    SettingsManager settings;
    PortalBackend backend(&settings);
    backend.requestSession();

    // First Start is denied; retry starts a fresh request. The mock then emits a late
    // Response on the abandoned request path, which must not affect the new session.
    QVERIFY(waitForState(backend, PortalState::Denied));
    backend.retry();
    QVERIFY(waitForState(backend, PortalState::Authorized));

    QTest::qWait(700);
    QVERIFY2(backend.state() == PortalState::Authorized,
             "a stale Response changed the authorized session");
}

void PortalTest::rejectedTokenClearedAndRetried() {
    MockPortal mock(QStringLiteral("rejectedToken"));
    QVERIFY(mock.start());

    SettingsManager settings;
    settings.savePortalRestoreToken(QStringLiteral("stale-token"));
    PortalBackend backend(&settings);
    backend.requestSession();

    QVERIFY(waitForState(backend, PortalState::Authorized));
    // The rejected token was removed and the fresh grant's token is stored instead.
    QCOMPARE(settings.loadPortalRestoreToken(), QString::fromLatin1(kRestoreToken));
}

void PortalTest::sessionClosedFlagsUnavailable() {
    MockPortal mock(QStringLiteral("sessionClosed"));
    QVERIFY(mock.start());

    SettingsManager settings;
    PortalBackend backend(&settings);
    backend.requestSession();

    QVERIFY(waitForState(backend, PortalState::Authorized));
    QVERIFY(waitForState(backend, PortalState::Unavailable, 5000));
    QVERIFY(!backend.capabilities().canInject);
}

void PortalTest::tokenNeverLogged() {
    const QString logPath = m_configDir.filePath(QStringLiteral("portal-debug.log"));
    std::fflush(stderr);
    const int savedStderr = dup(fileno(stderr));
    QVERIFY(savedStderr >= 0);
    FILE* redirected = std::freopen(logPath.toLocal8Bit().constData(), "w", stderr);
    QVERIFY(redirected);

    {
        MockPortal mock(QStringLiteral("allow"));
        QVERIFY(mock.start());

        SettingsManager settings;
        PortalBackend backend(&settings);
        backend.requestSession();
        QVERIFY(waitForState(backend, PortalState::Authorized));
        QCOMPARE(settings.loadPortalRestoreToken(), QString::fromLatin1(kRestoreToken));
    }

    std::fflush(stderr);
    dup2(savedStderr, fileno(stderr));
    close(savedStderr);

    QFile log(logPath);
    QVERIFY(log.open(QIODevice::ReadOnly | QIODevice::Text));
    const QString text = QString::fromUtf8(log.readAll());
    QVERIFY2(!text.contains(QString::fromLatin1(kRestoreToken)),
             "the restore token appeared in debug output");
    QVERIFY2(text.contains(QStringLiteral("<redacted>")),
             "secret results were not redacted in debug output");
}

QTEST_GUILESS_MAIN(PortalTest)
#include "test_portal.moc"
