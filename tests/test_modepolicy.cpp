#include <QtTest>

#include <QByteArray>

#include "backend/ModePolicy.h"

using osk::backend::BackendMode;
using osk::backend::backendModeFromEnvironment;
using osk::backend::backendModeName;
using osk::backend::parseBackendMode;
using osk::backend::portalAllowed;
using osk::backend::sessionIsWayland;
using osk::backend::x11Allowed;

class ModePolicyTest : public QObject {
    Q_OBJECT

private slots:
    void parsesKnownValues();
    void modeTable();
    void readsEnvironment();
};

static int modeValue(BackendMode mode) {
    return static_cast<int>(mode);
}

void ModePolicyTest::parsesKnownValues() {
    QCOMPARE(modeValue(parseBackendMode(QStringLiteral("auto"))), modeValue(BackendMode::Auto));
    QCOMPARE(modeValue(parseBackendMode(QStringLiteral("x11"))), modeValue(BackendMode::X11));
    QCOMPARE(modeValue(parseBackendMode(QStringLiteral("wayland"))), modeValue(BackendMode::Wayland));

    // Trimmed and case-insensitive, like the old inline parser.
    QCOMPARE(modeValue(parseBackendMode(QStringLiteral("  X11  "))), modeValue(BackendMode::X11));
    QCOMPARE(modeValue(parseBackendMode(QStringLiteral("Wayland"))), modeValue(BackendMode::Wayland));

    // Unknown and empty values fall back to auto, never to an explicit backend.
    QCOMPARE(modeValue(parseBackendMode(QStringLiteral("bogus"))), modeValue(BackendMode::Auto));
    QCOMPARE(modeValue(parseBackendMode(QString())), modeValue(BackendMode::Auto));
}

void ModePolicyTest::modeTable() {
    // Explicit modes ignore the session type.
    QVERIFY(portalAllowed(BackendMode::Wayland, true));
    QVERIFY(portalAllowed(BackendMode::Wayland, false));
    QVERIFY(!portalAllowed(BackendMode::X11, true));
    QVERIFY(!portalAllowed(BackendMode::X11, false));
    QVERIFY(x11Allowed(BackendMode::X11, true));
    QVERIFY(x11Allowed(BackendMode::X11, false));
    QVERIFY(!x11Allowed(BackendMode::Wayland, true));
    QVERIFY(!x11Allowed(BackendMode::Wayland, false));

    // Auto follows the session: portal on Wayland, XTEST on X11.
    QVERIFY(portalAllowed(BackendMode::Auto, true));
    QVERIFY(!portalAllowed(BackendMode::Auto, false));
    QVERIFY(!x11Allowed(BackendMode::Auto, true));
    QVERIFY(x11Allowed(BackendMode::Auto, false));

    // Security rule: auto on Wayland must never fall back to XTEST.
    QVERIFY(!x11Allowed(BackendMode::Auto, true));

    // Names feed status text and debug output.
    QCOMPARE(backendModeName(BackendMode::Auto), QStringLiteral("auto"));
    QCOMPARE(backendModeName(BackendMode::X11), QStringLiteral("x11"));
    QCOMPARE(backendModeName(BackendMode::Wayland), QStringLiteral("wayland"));
}

void ModePolicyTest::readsEnvironment() {
    const QByteArray oldMode = qgetenv("OSK_BACKEND");
    const QByteArray oldSession = qgetenv("XDG_SESSION_TYPE");
    const bool hadWaylandDisplay = qEnvironmentVariableIsSet("WAYLAND_DISPLAY");
    const QByteArray oldWaylandDisplay = qgetenv("WAYLAND_DISPLAY");

    qputenv("OSK_BACKEND", "wayland");
    QCOMPARE(modeValue(backendModeFromEnvironment()), modeValue(BackendMode::Wayland));
    qputenv("OSK_BACKEND", "nonsense");
    QCOMPARE(modeValue(backendModeFromEnvironment()), modeValue(BackendMode::Auto));
    qunsetenv("OSK_BACKEND");
    QCOMPARE(modeValue(backendModeFromEnvironment()), modeValue(BackendMode::Auto));

    qputenv("XDG_SESSION_TYPE", "wayland");
    qunsetenv("WAYLAND_DISPLAY");
    QVERIFY(sessionIsWayland());

    qputenv("XDG_SESSION_TYPE", "x11");
    QVERIFY(!sessionIsWayland());

    // WAYLAND_DISPLAY is enough even when XDG_SESSION_TYPE is missing.
    qunsetenv("XDG_SESSION_TYPE");
    qputenv("WAYLAND_DISPLAY", "wayland-0");
    QVERIFY(sessionIsWayland());

    qunsetenv("WAYLAND_DISPLAY");
    QVERIFY(!sessionIsWayland());

    if (oldMode.isEmpty()) qunsetenv("OSK_BACKEND");
    else qputenv("OSK_BACKEND", oldMode);
    if (oldSession.isEmpty()) qunsetenv("XDG_SESSION_TYPE");
    else qputenv("XDG_SESSION_TYPE", oldSession);
    if (hadWaylandDisplay) qputenv("WAYLAND_DISPLAY", oldWaylandDisplay);
    else qunsetenv("WAYLAND_DISPLAY");
}

QTEST_GUILESS_MAIN(ModePolicyTest)
#include "test_modepolicy.moc"
