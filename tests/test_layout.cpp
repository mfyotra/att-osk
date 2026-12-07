#include <QtTest/QtTest>
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>

#include "layout/LayoutModel.h"

class LayoutTest : public QObject {
    Q_OBJECT

private slots:
    void loadsClassicTkl();
    void failsOnInvalid();
    void failsOnMissing();
};

static QString layoutPath() {
    // tests run from build dir or source context; try common relative locations
    const QStringList candidates = {
        QDir::current().filePath("data/layouts/classic-tkl.json"),
        QDir::current().filePath("../data/layouts/classic-tkl.json"),
        QDir::current().filePath("../../data/layouts/classic-tkl.json")
    };
    for (const QString& c : candidates) {
        if (QFileInfo::exists(c)) return QFileInfo(c).absoluteFilePath();
    }
    return {};
}

void LayoutTest::loadsClassicTkl() {
    const QString path = layoutPath();
    QVERIFY2(!path.isEmpty(), "Could not locate classic-tkl.json for test");
    QString err;
    auto model = osk::layout::LayoutModel::loadFromFile(path, &err);
    QVERIFY2(model.has_value(), qPrintable(QString("Load failed: %1").arg(err)));
    QCOMPARE(model->meta.name, QStringLiteral("classic-tkl"));
    QCOMPARE(model->meta.unitPxAt100, 40.0);
    QCOMPARE(model->meta.contentWidthU, 19.60);
    QCOMPARE(model->meta.contentHeightU, 6.65);
    QCOMPARE(model->keys.size(), 87); // TKL without numpad

    bool foundEsc = false, foundEnter = false, foundPrtSc = false, foundRight = false;
    bool foundNumpad = false;
    bool foundTwoSymbol = false;
    for (const auto& k : model->keys) {
        if (k.group == "numpad" || k.id.startsWith("kp_")) foundNumpad = true;
        if (k.id == "esc") { foundEsc = true; QCOMPARE(k.x, 0.00); QCOMPARE(k.y, 0.00); QCOMPARE(k.w, 1.00); QCOMPARE(k.h, 1.00); }
        if (k.id == "enter") { foundEnter = true; QCOMPARE(k.x, 14.00); QCOMPARE(k.y, 3.45); QCOMPARE(k.w, 1.90); }
        if (k.id == "prtsc") { foundPrtSc = true; QCOMPARE(k.x, 16.40); QCOMPARE(k.y, 0.00); }
        if (k.id == "right") { foundRight = true; QCOMPARE(k.x, 18.60); QCOMPARE(k.y, 5.65); }
        if (k.id == "8" && k.secondaryLabel == "*") foundTwoSymbol = true;
    }
    QVERIFY(foundEsc);
    QVERIFY(foundEnter);
    QVERIFY(foundPrtSc);
    QVERIFY(foundRight);
    QVERIFY(!foundNumpad);
    QVERIFY(foundTwoSymbol);
}

void LayoutTest::failsOnInvalid() {
    const QString bad = QDir::current().filePath("bad-layout.json");
    QFile f(bad);
    QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
    f.write("{\"meta\": {}}"); // missing required fields/keys
    f.close();
    QString err;
    auto model = osk::layout::LayoutModel::loadFromFile(bad, &err);
    QVERIFY(!model.has_value());
    QVERIFY(!err.isEmpty());
    QFile::remove(bad);
}

void LayoutTest::failsOnMissing() {
    QString err;
    auto model = osk::layout::LayoutModel::loadFromFile("/tmp/att-osk-does-not-exist-12345.json", &err);
    QVERIFY(!model.has_value());
    QVERIFY(!err.isEmpty());
}

QTEST_MAIN(LayoutTest)
#include "test_layout.moc"
