#include <QtTest>

#include <QApplication>
#include <QDir>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QWidget>
#include <memory>

#include "backend/interface/InputBackend.h"
#include "layout/LayoutModel.h"
#include "ui/KeyboardWindow.h"

using osk::backend::BackendCapabilities;
using osk::backend::BackendStatus;
using osk::backend::InjectionResult;
using osk::backend::InputBackend;
using osk::backend::KeyAction;

// Backend that counts what the UI asks it to type. It never touches a display server, so a
// self-check run through this backend proves whether the UI tried to inject at all.
class CountingBackend : public InputBackend {
public:
    BackendCapabilities probe() override { return m_caps; }
    const BackendCapabilities& capabilities() const override { return m_caps; }

    InjectionResult keyPressed(const KeyAction& key) override {
        pressed.append(key);
        return InjectionResult{true, false, QString()};
    }

    InjectionResult keyReleased(const KeyAction& key) override {
        released.append(key);
        return InjectionResult{true, false, QString()};
    }

    InjectionResult canProduce(const KeyAction&) const override {
        return InjectionResult{true, false, QString()};
    }

    QList<KeyAction> pressed;
    QList<KeyAction> released;

private:
    BackendCapabilities m_caps{true, BackendStatus::Ready, QStringLiteral("fake"), QString(), {}};
};

// Loses injection capability immediately after a press, modelling a portal grant that is
// revoked or a session that closes while a key is held.
class FlakyBackend : public InputBackend {
public:
    BackendCapabilities probe() override { return m_caps; }
    const BackendCapabilities& capabilities() const override { return m_caps; }

    InjectionResult keyPressed(const KeyAction& key) override {
        pressed.append(key);
        m_caps.canInject = false;
        return InjectionResult{true, false, QString()};
    }

    InjectionResult keyReleased(const KeyAction& key) override {
        released.append(key);
        return InjectionResult{true, false, QString()};
    }

    InjectionResult canProduce(const KeyAction&) const override {
        return InjectionResult{true, false, QString()};
    }

    QList<KeyAction> pressed;
    QList<KeyAction> released;

private:
    BackendCapabilities m_caps{true, BackendStatus::Ready, QStringLiteral("flaky"), QString(), {}};
};

class SelfCheckTest : public QObject {
    Q_OBJECT

private slots:
    void initTestCase();
    void doesNotInjectByDefault();
    void injectsOnlyWhenAsked();
    void pressReleaseSymmetry();

private:
    QTemporaryDir m_configDir;
};

void SelfCheckTest::initTestCase() {
    // KeyboardWindow owns a SettingsManager; keep it away from the real config directory.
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

void SelfCheckTest::doesNotInjectByDefault() {
    const QString path = layoutPath();
    QVERIFY2(!path.isEmpty(), "Could not locate classic-tkl.json for self-check test");
    QString err;
    auto model = osk::layout::LayoutModel::loadFromFile(path, &err);
    QVERIFY2(model.has_value(), qPrintable(QString("Load failed: %1").arg(err)));

    auto backend = std::make_shared<CountingBackend>();
    osk::ui::KeyboardWindow win(*model, backend);
    win.move(0, 0);

    QString reason;
    const bool ok = win.runSelfCheck(&reason, false);
    // The offscreen platform cannot move a real window, so the drag phase of the self-check
    // is expected to report drag-not-live. It runs after the injection decision, which is
    // what this test measures.
    if (!ok) QCOMPARE(reason, QStringLiteral("drag-not-live"));
    QCOMPARE(static_cast<int>(backend->pressed.size()), 0);
    QCOMPARE(static_cast<int>(backend->released.size()), 0);
}

void SelfCheckTest::injectsOnlyWhenAsked() {
    const QString path = layoutPath();
    QVERIFY2(!path.isEmpty(), "Could not locate classic-tkl.json for self-check test");
    QString err;
    auto model = osk::layout::LayoutModel::loadFromFile(path, &err);
    QVERIFY2(model.has_value(), qPrintable(QString("Load failed: %1").arg(err)));

    auto backend = std::make_shared<CountingBackend>();
    osk::ui::KeyboardWindow win(*model, backend);
    win.move(0, 0);

    QString reason;
    const bool ok = win.runSelfCheck(&reason, true);
    // Same offscreen drag limitation as above; injection has already happened by then.
    if (!ok) QCOMPARE(reason, QStringLiteral("drag-not-live"));
    QCOMPARE(static_cast<int>(backend->pressed.size()), 1);
    QCOMPARE(static_cast<int>(backend->released.size()), 1);
    QCOMPARE(backend->pressed.first().keyId, QStringLiteral("a"));
}

void SelfCheckTest::pressReleaseSymmetry() {
    const QString path = layoutPath();
    QVERIFY2(!path.isEmpty(), "Could not locate classic-tkl.json for symmetry test");
    QString err;
    auto model = osk::layout::LayoutModel::loadFromFile(path, &err);
    QVERIFY2(model.has_value(), qPrintable(QString("Load failed: %1").arg(err)));

    auto backend = std::make_shared<FlakyBackend>();
    osk::ui::KeyboardWindow win(*model, backend);
    win.show();
    QVERIFY(win.isVisible());
    QApplication::processEvents();

    QWidget* keyA = nullptr;
    for (auto* w : win.findChildren<QWidget*>()) {
        if (w->property("oskKeyId").toString() == QLatin1String("a")) {
            keyA = w;
            break;
        }
    }
    QVERIFY(keyA);

    QTest::mousePress(keyA, Qt::LeftButton);
    QCOMPARE(static_cast<int>(backend->pressed.size()), 1);
    QVERIFY(!backend->capabilities().canInject); // capability dropped mid-press

    // The release still has to reach the backend that handled the press. Gating it on the
    // current capability would leave the target key held down.
    QTest::mouseRelease(keyA, Qt::LeftButton);
    QCOMPARE(static_cast<int>(backend->released.size()), 1);
    QCOMPARE(backend->released.first().keyId, QStringLiteral("a"));
}

QTEST_MAIN(SelfCheckTest)
#include "test_selfcheck.moc"
