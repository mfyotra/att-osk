#include <QtTest>

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSettings>
#include <QTemporaryDir>

#include "settings/SettingsManager.h"

using osk::settings::SettingsManager;

class SettingsTest : public QObject {
    Q_OBJECT

private slots:
    void createsPrivateConfiguration();
    void returnsDefaultsWhenUnset();
    void negativeSizeFallsBackToDefault();
    void ignoresNonPositiveSizeOnSave();
    void clampsNegativeOverlayMargins();
    void portalTokenRoundTripAndClear();
};

// Point QSettings at a throwaway config root so the test never touches the real one.
static void useTempConfig(const QTemporaryDir& dir) {
    qputenv("XDG_CONFIG_HOME", dir.path().toUtf8());
}

static QString configFilePath(const QTemporaryDir& dir) {
    return QDir(dir.path()).filePath(QStringLiteral("att-osk/att-osk.conf"));
}

void SettingsTest::createsPrivateConfiguration() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    useTempConfig(dir);

    SettingsManager settings;
    settings.saveWindowPosition(QPoint(12, 34));

    const QString file = configFilePath(dir);
    QVERIFY2(QFileInfo::exists(file), qPrintable(QStringLiteral("Missing config file: %1").arg(file)));

    const QFileDevice::Permissions forbidden =
        QFileDevice::ReadGroup | QFileDevice::WriteGroup | QFileDevice::ExeGroup
        | QFileDevice::ReadOther | QFileDevice::WriteOther | QFileDevice::ExeOther;

    const QFileDevice::Permissions filePerms = QFileInfo(file).permissions();
    QVERIFY(filePerms & QFileDevice::ReadOwner);
    QVERIFY(filePerms & QFileDevice::WriteOwner);
    QCOMPARE(filePerms & forbidden, QFileDevice::Permissions());

    const QString dirPath = QFileInfo(file).absolutePath();
    QCOMPARE(QFileInfo(dirPath).permissions() & forbidden, QFileDevice::Permissions());
}

void SettingsTest::returnsDefaultsWhenUnset() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    useTempConfig(dir);

    SettingsManager settings;
    QCOMPARE(settings.loadWindowPosition(QPoint(100, 100)), QPoint(100, 100));
    QCOMPARE(settings.loadWindowSize(QSize(640, 480)), QSize(640, 480));
    QVERIFY(settings.loadPortalRestoreToken().isEmpty());
    QVERIFY(!settings.hasOverlayMargins());
    QCOMPARE(settings.loadOverlayMarginLeft(7), 7);
    QCOMPARE(settings.loadOverlayMarginBottom(9), 9);
}

void SettingsTest::negativeSizeFallsBackToDefault() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    useTempConfig(dir);

    {
        // Simulate a hand-edited or corrupted config file.
        QSettings raw(QStringLiteral("att-osk"), QStringLiteral("att-osk"));
        raw.setValue("window/width", -3);
        raw.setValue("window/height", 0);
        raw.sync();
    }

    SettingsManager settings;
    QCOMPARE(settings.loadWindowSize(QSize(640, 480)), QSize(640, 480));
}

void SettingsTest::ignoresNonPositiveSizeOnSave() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    useTempConfig(dir);

    SettingsManager settings;
    settings.saveWindowSize(QSize(0, 100));
    QCOMPARE(settings.loadWindowSize(QSize(640, 480)), QSize(640, 480));
}

void SettingsTest::clampsNegativeOverlayMargins() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    useTempConfig(dir);

    SettingsManager settings;
    settings.saveOverlayMargins(-5, -9);
    QVERIFY(settings.hasOverlayMargins());
    QCOMPARE(settings.loadOverlayMarginLeft(42), 0);
    QCOMPARE(settings.loadOverlayMarginBottom(42), 0);
}

void SettingsTest::portalTokenRoundTripAndClear() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    useTempConfig(dir);

    SettingsManager settings;
    QVERIFY(settings.loadPortalRestoreToken().isEmpty());

    settings.savePortalRestoreToken(QStringLiteral("token-value"));
    QCOMPARE(settings.loadPortalRestoreToken(), QStringLiteral("token-value"));

    settings.clearPortalRestoreToken();
    QVERIFY(settings.loadPortalRestoreToken().isEmpty());
}

QTEST_GUILESS_MAIN(SettingsTest)
#include "test_settings.moc"
