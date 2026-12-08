#include <QtTest/QtTest>
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>

#include "layout/LayoutModel.h"

class LayoutTest : public QObject {
    Q_OBJECT

private slots:
    void loadsClassicTkl();
    void failsOnInvalid();
    void failsOnMissing();
    void rejectsUnsafeLayouts();
};

static QString layoutPath() {
#ifdef OSK_TEST_DATA_DIR
    const QString path = QDir(QStringLiteral(OSK_TEST_DATA_DIR)).filePath("classic-tkl.json");
    if (QFileInfo::exists(path)) return QFileInfo(path).absoluteFilePath();
#endif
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

void LayoutTest::rejectsUnsafeLayouts() {
    const QString base = layoutPath();
    QVERIFY2(!base.isEmpty(), "Could not locate classic-tkl.json for test");
    QFile baseFile(base);
    QVERIFY(baseFile.open(QIODevice::ReadOnly));
    const QJsonObject original = QJsonDocument::fromJson(baseFile.readAll()).object();
    baseFile.close();
    QVERIFY(!original.isEmpty());

    QTemporaryDir dir;
    QVERIFY(dir.isValid());

    auto writeVariant = [&](const QString& name, const QJsonObject& root) -> QString {
        const QString path = dir.filePath(name);
        QFile f(path);
        if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) return {};
        f.write(QJsonDocument(root).toJson());
        f.close();
        return path;
    };
    auto expectRejected = [&](const QString& name, const QJsonObject& root) {
        const QString path = writeVariant(name, root);
        QVERIFY(!path.isEmpty());
        QString err;
        auto model = osk::layout::LayoutModel::loadFromFile(path, &err);
        QVERIFY2(!model.has_value(), qPrintable(QString("accepted unsafe layout: %1").arg(name)));
        QVERIFY(!err.isEmpty());
    };

    QJsonObject root = original;
    QJsonArray keys = root.value("keys").toArray();

    // Geometry far outside the allowed range.
    {
        QJsonObject k = keys.at(0).toObject();
        k["w"] = 1e308;
        QJsonArray bad = keys;
        bad.replace(0, k);
        QJsonObject r = root;
        r["keys"] = bad;
        expectRejected("huge-geometry.json", r);
    }

    // Multi-code-point symbol.
    {
        QJsonObject k = keys.at(0).toObject();
        k["symbol"] = QStringLiteral("ab");
        QJsonArray bad = keys;
        bad.replace(0, k);
        QJsonObject r = root;
        r["keys"] = bad;
        expectRejected("multi-symbol.json", r);
    }

    // Action that does not match the key kind.
    {
        QJsonObject k = keys.at(0).toObject();
        k["kind"] = QStringLiteral("char");
        k["action"] = QStringLiteral("Return");
        QJsonArray bad = keys;
        bad.replace(0, k);
        QJsonObject r = root;
        r["keys"] = bad;
        expectRejected("kind-action-mismatch.json", r);
    }

    // Overlapping key rectangles.
    {
        QJsonObject a = keys.at(0).toObject();
        QJsonObject b = keys.at(1).toObject();
        b["x"] = a.value("x");
        b["y"] = a.value("y");
        QJsonArray bad = keys;
        bad.replace(1, b);
        QJsonObject r = root;
        r["keys"] = bad;
        expectRejected("overlap.json", r);
    }

    // File larger than the size cap.
    {
        const QString path = dir.filePath("oversized.json");
        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
        QByteArray data = QJsonDocument(root).toJson();
        data += QByteArray(300 * 1024, ' ');
        f.write(data);
        f.close();
        QString err;
        auto model = osk::layout::LayoutModel::loadFromFile(path, &err);
        QVERIFY(!model.has_value());
    }
}

QTEST_MAIN(LayoutTest)
#include "test_layout.moc"
