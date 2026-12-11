#include <QApplication>
#include <QCommandLineParser>
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QGuiApplication>
#include <QIcon>
#include <QLockFile>
#include <QMessageBox>
#include <QStandardPaths>
#include <QDebug>
#include <QtGlobal>

#include <memory>
#include <cstdio>
#include <csignal>

#if defined(Q_OS_UNIX)
#include <QSocketNotifier>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

#include "layout/LayoutModel.h"
#include "ui/KeyboardWindow.h"
#include "backend/interface/InputBackend.h"
#ifdef OSK_WITH_X11
#include "backend/x11/X11Backend.h"
#endif
#include "backend/wayland/PortalBackend.h"
#include "backend/CompositeBackend.h"
#include "util/Debug.h"
#include "settings/SettingsManager.h"

namespace {

// Translation context for the non-QObject CLI/app strings.
QString trApp(const char* text) {
    return QCoreApplication::translate("main", text);
}

QString findLayoutPath() {
    // Search the installed data directory first, then the build-tree data directory. No
    // current-directory or relative fallback: a planted layout must not be picked up.
    QStringList candidates;
#ifdef OSK_INSTALL_DATA_DIR
    candidates << QDir(QString::fromUtf8(OSK_INSTALL_DATA_DIR)).filePath(QStringLiteral("layouts/classic-tkl.json"));
#endif
#ifdef OSK_SOURCE_DATA_DIR
    candidates << QDir(QString::fromUtf8(OSK_SOURCE_DATA_DIR)).filePath(QStringLiteral("layouts/classic-tkl.json"));
#endif
    for (const QString& c : candidates) {
        if (QFileInfo::exists(c)) return QFileInfo(c).absoluteFilePath();
    }
    return {};
}

#if defined(Q_OS_UNIX)
int g_signalFd[2] = {-1, -1};

void unixSignalHandler(int) {
    if (g_signalFd[0] == -1) return;
    char a = 1;
    const auto ignored = ::write(g_signalFd[0], &a, sizeof(a));
    (void)ignored;
}

void installUnixSignalHandlers(QCoreApplication* app) {
    if (::socketpair(AF_UNIX, SOCK_STREAM, 0, g_signalFd) != 0) {
        std::fprintf(stderr, "att-osk: failed to create signal socketpair\n");
        return;
    }

    auto* notifier = new QSocketNotifier(g_signalFd[1], QSocketNotifier::Read, app);
    QObject::connect(notifier, &QSocketNotifier::activated, app, [notifier](int) {
        notifier->setEnabled(false);
        char tmp;
        const auto ignored = ::read(g_signalFd[1], &tmp, sizeof(tmp));
        (void)ignored;
        notifier->setEnabled(true);
        // Clean shutdown path (same as window close): triggers aboutToQuit -> release modifiers, etc.
        QCoreApplication::quit();
    });

    struct sigaction sa;
    sa.sa_handler = unixSignalHandler;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = SA_RESTART;
    if (sigaction(SIGINT, &sa, nullptr) != 0) {
        std::fprintf(stderr, "att-osk: failed to install SIGINT handler\n");
    }
    if (sigaction(SIGTERM, &sa, nullptr) != 0) {
        std::fprintf(stderr, "att-osk: failed to install SIGTERM handler\n");
    }
}
#endif

} // namespace

int main(int argc, char* argv[]) {
#if defined(Q_OS_UNIX)
    // Restrictive umask before anything creates a file. The instance lock below is taken
    // before SettingsManager (which also sets this) is constructed, and in the /tmp fallback
    // a default umask would leave the lock file world-readable.
    ::umask(0077);
#endif
    QApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("att-osk"));
    app.setOrganizationName(QStringLiteral("att-osk"));
    // The icon is installed into the hicolor theme; in a build tree the lookup simply finds
    // nothing and the window keeps the toolkit default.
    app.setWindowIcon(QIcon::fromTheme(QStringLiteral("att-osk")));
#ifdef OSK_VERSION
    app.setApplicationVersion(QStringLiteral(OSK_VERSION));
#endif
    app.setQuitOnLastWindowClosed(true);

    QCommandLineParser parser;
    parser.setApplicationDescription(trApp("Floating on-screen keyboard for X11 and Wayland."));
    parser.addHelpOption();
    parser.addVersionOption();
    const QCommandLineOption backendOption(
        QStringLiteral("backend"),
        trApp("Backend for this run: auto, x11, or wayland."),
        QStringLiteral("mode"));
    const QCommandLineOption selfCheckOption(
        QStringLiteral("self-check"),
        trApp("Run the local checks without typing into any window."));
    const QCommandLineOption selfCheckInjectOption(
        QStringLiteral("self-check-inject"),
        trApp("Run the checks and type one key into the focused window."));
    const QCommandLineOption checkLayoutOption(
        QStringLiteral("check-layout"),
        trApp("Print the resolved layout path and key count, then exit."));
    const QCommandLineOption portalPersistOption(
        QStringLiteral("portal-persist"),
        trApp("Ask the desktop to remember the portal grant across launches."));
    parser.addOption(backendOption);
    parser.addOption(selfCheckOption);
    parser.addOption(selfCheckInjectOption);
    parser.addOption(checkLayoutOption);
    parser.addOption(portalPersistOption);
    parser.process(app);

    // Advanced, one-run backend override. On Wayland, auto is portal-only; use --backend=x11
    // (or OSK_BACKEND=x11) to opt in. It never changes a saved setting.
    if (parser.isSet(backendOption)) {
        const QString mode = parser.value(backendOption).trimmed().toLower();
        if (mode == QLatin1String("auto") || mode == QLatin1String("wayland") || mode == QLatin1String("x11")) {
            qputenv("OSK_BACKEND", mode.toUtf8());
        } else {
            std::fprintf(stderr, "att-osk: invalid --backend value '%s' (use auto, wayland, or x11)\n",
                         mode.toUtf8().constData());
            return 2;
        }
    }

    const QString platform = QGuiApplication::platformName();
    if (osk::debug::backend()) {
        std::fprintf(stdout, "att-osk: Qt platform=%s\n", platform.toUtf8().constData());
        std::fflush(stdout);
    }

    const QString layoutPath = findLayoutPath();
    if (layoutPath.isEmpty()) {
        const QString msg = trApp("Failed to locate layout file (expected data/layouts/classic-tkl.json).");
        qCritical().noquote() << msg;
        QMessageBox::critical(nullptr, QStringLiteral("att-osk"), msg);
        return 2;
    }

    QString error;
    auto modelOpt = osk::layout::LayoutModel::loadFromFile(layoutPath, &error);
    if (!modelOpt) {
        const QString msg = trApp("Failed to load layout: %1").arg(error);
        qCritical().noquote() << msg;
        QMessageBox::critical(nullptr, QStringLiteral("att-osk"), msg);
        return 3;
    }

    // Non-interactive layout check: useful for installed-build smoke tests. Does not touch
    // the backend, the portal, or the window.
    if (parser.isSet(checkLayoutOption)) {
        std::fprintf(stdout, "att-osk: layout=%s keys=%d\n",
                     layoutPath.toUtf8().constData(), static_cast<int>(modelOpt->keys.size()));
        std::fflush(stdout);
        return 0;
    }

    // Refuse a second instance: two keyboards would fight over the same portal session and
    // config file. The lock lives in the per-user runtime directory when available.
    QString lockDir = QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);
    if (lockDir.isEmpty()) lockDir = QDir::tempPath();
    QLockFile instanceLock(QDir(lockDir).filePath(QStringLiteral("att-osk.lock")));
    if (!instanceLock.tryLock(100)) {
        const QString msg = trApp("att-osk is already running.");
        qCritical().noquote() << msg;
        QMessageBox::critical(nullptr, QStringLiteral("att-osk"), msg);
        return 4;
    }

    // Composite backend (X11 + Wayland portal). The mode is auto unless OSK_BACKEND says otherwise.
    osk::settings::SettingsManager settingsMgr;

    std::shared_ptr<osk::backend::x11::X11Backend> x11Backend;
#ifdef OSK_WITH_X11
    x11Backend = std::make_shared<osk::backend::x11::X11Backend>();
#endif
    auto portalBackend = std::make_shared<osk::backend::wayland::PortalBackend>(&settingsMgr);
    if (parser.isSet(portalPersistOption)) portalBackend->setPersistPermission(true);
    auto composite = std::make_shared<osk::backend::CompositeBackend>(x11Backend, portalBackend);
    std::shared_ptr<osk::backend::InputBackend> backend = composite;

    const auto caps = backend->probe();
    if (osk::debug::backend()) {
        std::fprintf(stdout, "att-osk: backend=%s canInject=%d\n", caps.backendName.toUtf8().constData(), caps.canInject ? 1 : 0);
        std::fprintf(stdout, "att-osk: backend status: %s\n", caps.statusMessage.toUtf8().constData());
        for (const auto& lim : caps.limitations) {
            std::fprintf(stdout, "att-osk: backend limitation: %s\n", lim.toUtf8().constData());
        }
        std::fflush(stdout);
    }

    // On Wayland sessions (or when mode demands), request portal session in background; status updates shown in UI.
    composite->startAsync();

    // Clean shutdown (window close / quit / SIGINT / SIGTERM): release held modifiers, close portal session, close X11.
    // Capture a raw pointer: the lambda must not extend the backend lifetime past the settings object.
    QObject::connect(&app, &QCoreApplication::aboutToQuit, &app, [rawBackend = backend.get()]() {
        if (rawBackend) rawBackend->shutdown();
    });

    osk::ui::KeyboardWindow window(*modelOpt, backend, &settingsMgr);
    const bool selfCheck = parser.isSet(selfCheckOption);
    const bool selfCheckInject = parser.isSet(selfCheckInjectOption);
    if (!selfCheck && !selfCheckInject) {
        window.show();
    }

#if defined(Q_OS_UNIX)
    installUnixSignalHandlers(&app);
#endif

    if (selfCheck || selfCheckInject) {
        QString reason;
        const bool ok = window.runSelfCheck(&reason, selfCheckInject);
        // Ensure clean shutdown.
        QCoreApplication::processEvents();
        if (backend) backend->shutdown();
        return ok ? 0 : 1;
    }

    const int rc = app.exec();
    // Safety net if quit path was bypassed; idempotent w.r.t. held-modifier state.
    if (backend) backend->shutdown();
    return rc;
}
