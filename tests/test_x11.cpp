#include <QtTest>

#include <QAbstractButton>
#include <QApplication>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QThread>
#include <QWidget>

#include "backend/CompositeBackend.h"
#include "backend/wayland/PortalBackend.h"
#include "backend/x11/X11Backend.h"
#include "layout/LayoutModel.h"
#include "settings/SettingsManager.h"
#include "ui/KeyboardWindow.h"

// Xlib defines None/Bool/Status macros. Include it after the project headers so the layout
// enums parse cleanly, then drop None: it is not used by the calls below.
#include <X11/XKBlib.h>
#include <X11/Xlib.h>
#include <X11/keysym.h>
#undef None

using osk::backend::CompositeBackend;
using osk::backend::wayland::PortalBackend;
using osk::backend::x11::X11Backend;

// Integration checks for the real X11 backend. These need an X display with XTEST (the
// opt-in tools/x11-check.sh starts Xvfb for this) and are not part of the default ctest run.
class X11Test : public QObject {
    Q_OBJECT

private slots:
    void initTestCase();
    void injectsShiftBracketedKey();
    void mirrorsCapsLockFromServer();

private:
    QTemporaryDir m_configDir;
};

void X11Test::initTestCase() {
    QVERIFY2(m_configDir.isValid(), "Could not create temporary config directory");
    qputenv("XDG_CONFIG_HOME", m_configDir.path().toUtf8());
}

static QString layoutPath() {
#ifdef OSK_TEST_DATA_DIR
    const QString path = QDir(QStringLiteral(OSK_TEST_DATA_DIR)).filePath("classic-tkl.json");
    if (QFileInfo::exists(path)) return QFileInfo(path).absoluteFilePath();
#endif
    return {};
}

static QWidget* keyWidget(osk::ui::KeyboardWindow& win, const QString& id) {
    for (auto* w : win.findChildren<QWidget*>()) {
        if (w->property("oskKeyId").toString() == id) return w;
    }
    return nullptr;
}

static QString keyIdForRole(const osk::layout::LayoutModel& model, osk::layout::KeyRole role) {
    for (const auto& key : model.keys) {
        if (key.role == role) return key.id;
    }
    return {};
}

void X11Test::injectsShiftBracketedKey() {
    if (!qEnvironmentVariableIsSet("DISPLAY")) QSKIP("No X display (run tools/x11-check.sh)");

    const QString path = layoutPath();
    QVERIFY2(!path.isEmpty(), "Could not locate classic-tkl.json");
    QString err;
    auto model = osk::layout::LayoutModel::loadFromFile(path, &err);
    QVERIFY2(model.has_value(), qPrintable(QString("Load failed: %1").arg(err)));

    osk::settings::SettingsManager settings;
    auto x11 = std::make_shared<X11Backend>();
    auto portal = std::make_shared<PortalBackend>(&settings);
    auto composite = std::make_shared<CompositeBackend>(x11, portal);

    const auto caps = composite->probe();
    QVERIFY2(caps.canInject, qPrintable(caps.statusMessage));

    osk::ui::KeyboardWindow win(*model, composite, &settings);
    win.show();
    QVERIFY(QTest::qWaitForWindowExposed(&win));

    // A focused target window receives the injected key events.
    Display* dpy = XOpenDisplay(nullptr);
    QVERIFY(dpy);
    const ::Window target = XCreateSimpleWindow(dpy, DefaultRootWindow(dpy), 0, 0, 200, 100, 0, 0, 0);
    XSelectInput(dpy, target, KeyPressMask | KeyReleaseMask);
    XMapWindow(dpy, target);
    XSync(dpy, False);
    XSetInputFocus(dpy, target, RevertToParent, CurrentTime);
    XSync(dpy, False);

    const QString shiftId = keyIdForRole(*model, osk::layout::KeyRole::Shift);
    QVERIFY(!shiftId.isEmpty());
    QWidget* shift = keyWidget(win, shiftId);
    QWidget* letterA = keyWidget(win, QStringLiteral("a"));
    QVERIFY(shift);
    QVERIFY(letterA);

    // Latch Shift through the UI, then type "a": the backend brackets Shift around it.
    QTest::mousePress(shift, Qt::LeftButton);
    QTest::mouseRelease(shift, Qt::LeftButton);
    QTest::mousePress(letterA, Qt::LeftButton);
    QTest::mouseRelease(letterA, Qt::LeftButton);

    QList<int> sequence;
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < 2000) {
        XSync(dpy, False);
        while (XPending(dpy) > 0) {
            XEvent ev;
            XNextEvent(dpy, &ev);
            if (ev.type == KeyPress || ev.type == KeyRelease) {
                sequence.append(static_cast<int>(ev.xkey.keycode));
            }
        }
        if (sequence.size() >= 4) break;
        QThread::msleep(10);
    }

    const int shiftCode = XKeysymToKeycode(dpy, XK_Shift_L);
    const int aCode = XKeysymToKeycode(dpy, XK_a);
    QCOMPARE(sequence, (QList<int>{shiftCode, aCode, aCode, shiftCode}));

    // Leave the server without a held modifier.
    composite->releaseAll();
    XDestroyWindow(dpy, target);
    XCloseDisplay(dpy);
}

void X11Test::mirrorsCapsLockFromServer() {
    if (!qEnvironmentVariableIsSet("DISPLAY")) QSKIP("No X display (run tools/x11-check.sh)");

    const QString path = layoutPath();
    QVERIFY2(!path.isEmpty(), "Could not locate classic-tkl.json");
    QString err;
    auto model = osk::layout::LayoutModel::loadFromFile(path, &err);
    QVERIFY2(model.has_value(), qPrintable(QString("Load failed: %1").arg(err)));

    osk::settings::SettingsManager settings;
    auto x11 = std::make_shared<X11Backend>();
    auto portal = std::make_shared<PortalBackend>(&settings);
    auto composite = std::make_shared<CompositeBackend>(x11, portal);

    const auto capsCaps = composite->probe();
    QVERIFY2(capsCaps.canInject, qPrintable(capsCaps.statusMessage));

    osk::ui::KeyboardWindow win(*model, composite, &settings);
    win.show();
    QVERIFY(QTest::qWaitForWindowExposed(&win));

    const QString capsId = keyIdForRole(*model, osk::layout::KeyRole::CapsLock);
    QVERIFY(!capsId.isEmpty());
    auto* capsButton = qobject_cast<QAbstractButton*>(keyWidget(win, capsId));
    QVERIFY(capsButton);

    Display* dpy = XOpenDisplay(nullptr);
    QVERIFY(dpy);

    // Query the server from this test's own connection. Using the backend's connection here
    // would let Xlib read the pending Xkb event into its queue, so the backend's notifier
    // would never see the socket become readable.
    auto serverCaps = [&]() {
        XkbStateRec state;
        if (XkbGetState(dpy, XkbUseCoreKbd, &state) != Success) return false;
        return (state.locked_mods & LockMask) != 0;
    };
    auto toggleServerCaps = [&]() {
        XkbLockModifiers(dpy, XkbUseCoreKbd, LockMask, serverCaps() ? 0 : LockMask);
        XSync(dpy, False);
    };
    // Normalize to off first; the UI must follow whichever state the server reports.
    if (serverCaps()) {
        toggleServerCaps();
        QTRY_VERIFY_WITH_TIMEOUT(!serverCaps(), 2000);
    }
    QTRY_VERIFY_WITH_TIMEOUT(!capsButton->isChecked(), 2000);

    // Toggle from outside (as a physical keyboard would): the app-internal UI state follows.
    toggleServerCaps();
    QTRY_VERIFY_WITH_TIMEOUT(serverCaps(), 2000);
    QTRY_VERIFY_WITH_TIMEOUT(capsButton->isChecked(), 2000);

    toggleServerCaps();
    QTRY_VERIFY_WITH_TIMEOUT(!serverCaps(), 2000);
    QTRY_VERIFY_WITH_TIMEOUT(!capsButton->isChecked(), 2000);

    XCloseDisplay(dpy);
}

QTEST_MAIN(X11Test)
#include "test_x11.moc"
