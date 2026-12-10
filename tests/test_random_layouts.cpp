#include <QtTest>

#include <QApplication>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRandomGenerator>
#include <QTemporaryDir>

#include "layout/LayoutModel.h"
#include "ui/KeyboardWindow.h"

// Property test: random but valid layouts must load, keep their key count, and construct a
// window. Run under -DOSK_SANITIZE=ON to check for undefined behaviour.
class RandomLayoutsTest : public QObject {
    Q_OBJECT

private slots:
    void initTestCase();
    void randomValidLayouts();

private:
    QTemporaryDir m_configDir;
    QTemporaryDir m_layoutDir;
};

void RandomLayoutsTest::initTestCase() {
    QVERIFY2(m_configDir.isValid(), "Could not create temporary config directory");
    QVERIFY2(m_layoutDir.isValid(), "Could not create temporary layout directory");
    qputenv("XDG_CONFIG_HOME", m_configDir.path().toUtf8());
}

static QJsonObject makeLayout(QRandomGenerator& rng, int rows, int cols) {
    const QString alphabet = QStringLiteral("abcdefghijklmnopqrstuvwxyz0123456789");
    QJsonArray keys;
    int index = 0;
    for (int row = 0; row < rows; ++row) {
        for (int col = 0; col < cols; ++col) {
            const QChar symbol = alphabet.at(rng.bounded(alphabet.size()));
            QJsonObject key;
            key.insert(QStringLiteral("id"), QStringLiteral("k%1").arg(index));
            key.insert(QStringLiteral("label"), QString(symbol));
            key.insert(QStringLiteral("x"), col * 2.0);
            key.insert(QStringLiteral("y"), row * 2.0);
            key.insert(QStringLiteral("w"), 1.0);
            key.insert(QStringLiteral("h"), 1.0);
            key.insert(QStringLiteral("group"), QStringLiteral("main"));
            key.insert(QStringLiteral("kind"), QStringLiteral("char"));
            key.insert(QStringLiteral("symbol"), QString(symbol));
            if (rng.bounded(4) == 0) {
                key.insert(QStringLiteral("secondaryLabel"),
                           QString(alphabet.at(rng.bounded(alphabet.size()))).toUpper());
            }
            keys.append(key);
            ++index;
        }
    }

    QJsonObject gaps;
    gaps.insert(QStringLiteral("key"), rng.bounded(6) / 2.0);
    gaps.insert(QStringLiteral("rowFuncGap"), rng.bounded(6) / 2.0);
    gaps.insert(QStringLiteral("mainNav"), rng.bounded(6) / 2.0);

    QJsonObject content;
    content.insert(QStringLiteral("w"), cols * 2.0 + rng.bounded(4));
    content.insert(QStringLiteral("h"), rows * 2.0 + rng.bounded(4));

    QJsonObject meta;
    meta.insert(QStringLiteral("name"), QStringLiteral("random"));
    meta.insert(QStringLiteral("version"), 1);
    meta.insert(QStringLiteral("unitPxAt100"), 8 + rng.bounded(40));
    meta.insert(QStringLiteral("padding"), rng.bounded(8) / 2.0);
    meta.insert(QStringLiteral("gaps"), gaps);
    meta.insert(QStringLiteral("contentSizeU"), content);

    QJsonObject root;
    root.insert(QStringLiteral("meta"), meta);
    root.insert(QStringLiteral("keys"), keys);
    return root;
}

void RandomLayoutsTest::randomValidLayouts() {
    QRandomGenerator rng(0x0a75c0deu);
    for (int iteration = 0; iteration < 200; ++iteration) {
        const int rows = 1 + static_cast<int>(rng.bounded(12));
        const int cols = 1 + static_cast<int>(rng.bounded(16));
        const QJsonObject root = makeLayout(rng, rows, cols);

        const QString path = m_layoutDir.filePath(QStringLiteral("layout_%1.json").arg(iteration));
        QFile file(path);
        QVERIFY2(file.open(QIODevice::WriteOnly | QIODevice::Truncate), qPrintable(path));
        file.write(QJsonDocument(root).toJson());
        file.close();

        QString error;
        const auto model = osk::layout::LayoutModel::loadFromFile(path, &error);
        QVERIFY2(model.has_value(), qPrintable(QStringLiteral("iteration %1: %2").arg(iteration).arg(error)));
        QCOMPARE(static_cast<int>(model->keys.size()), rows * cols);

        // The window path must also survive arbitrary (but valid) layouts.
        if (iteration < 10) {
            osk::ui::KeyboardWindow win(*model);
            win.show();
            QApplication::processEvents();
        }
    }
}

QTEST_MAIN(RandomLayoutsTest)
#include "test_random_layouts.moc"
