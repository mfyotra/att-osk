#include <QtTest>

#include "backend/PressBinding.h"
#include "backend/interface/InputBackend.h"

using osk::backend::BackendCapabilities;
using osk::backend::InjectionResult;
using osk::backend::InputBackend;
using osk::backend::KeyAction;
using osk::backend::PressBinding;

// Minimal backend that records the calls it receives. Tracks no platform state; the test
// only cares where a release is routed.
class FakeBackend : public InputBackend {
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
    BackendCapabilities m_caps;
};

class BackendTest : public QObject {
    Q_OBJECT

private slots:
    void releaseGoesToTheBackendThatHandledThePress();
    void releaseUsesTheActionRecordedAtPress();
    void releaseWithoutPressDoesNotOrphan();
    void releaseAllReleasesEveryHeldKey();
};

static KeyAction actionFor(const QString& id) {
    KeyAction key;
    key.keyId = id;
    key.label = id.toUpper();
    key.symbol = id;
    key.kind = QStringLiteral("char");
    key.isLetter = true;
    return key;
}

void BackendTest::releaseGoesToTheBackendThatHandledThePress() {
    FakeBackend pressBackend;
    FakeBackend releaseBackend;

    PressBinding binding;
    const KeyAction a = actionFor(QStringLiteral("a"));
    InputBackend* activeBackend = &pressBackend;
    binding.record(a, activeBackend);

    // Simulate the active backend changing between press and release.
    activeBackend = &releaseBackend;
    QCOMPARE(activeBackend, static_cast<InputBackend*>(&releaseBackend));

    InjectionResult result;
    QVERIFY(binding.release(a.keyId, &result));

    QVERIFY(result.ok);
    QCOMPARE(pressBackend.released.size(), 1);
    QCOMPARE(pressBackend.released.first().keyId, a.keyId);
    QCOMPARE(releaseBackend.released.size(), 0);
    QVERIFY(binding.isEmpty());
}

void BackendTest::releaseUsesTheActionRecordedAtPress() {
    FakeBackend backend;
    PressBinding binding;

    const KeyAction pressAction = actionFor(QStringLiteral("a"));
    binding.record(pressAction, &backend);

    // The release request only carries the key id; the recorded action must be reused.
    QVERIFY(binding.release(QStringLiteral("a")));
    QCOMPARE(backend.released.size(), 1);
    QCOMPARE(backend.released.first().keyId, pressAction.keyId);
    QCOMPARE(backend.released.first().symbol, pressAction.symbol);
}

void BackendTest::releaseWithoutPressDoesNotOrphan() {
    FakeBackend backend;
    PressBinding binding;

    InjectionResult result;
    QVERIFY(!binding.release(QStringLiteral("a"), &result));
    QCOMPARE(backend.released.size(), 0);
}

void BackendTest::releaseAllReleasesEveryHeldKey() {
    FakeBackend first;
    FakeBackend second;
    PressBinding binding;

    binding.record(actionFor(QStringLiteral("a")), &first);
    binding.record(actionFor(QStringLiteral("b")), &second);

    binding.releaseAll();

    QCOMPARE(first.released.size(), 1);
    QCOMPARE(first.released.first().keyId, QStringLiteral("a"));
    QCOMPARE(second.released.size(), 1);
    QCOMPARE(second.released.first().keyId, QStringLiteral("b"));
    QVERIFY(binding.isEmpty());

    // A second release-all must not invent another release.
    binding.releaseAll();
    QCOMPARE(first.released.size(), 1);
    QCOMPARE(second.released.size(), 1);
}

QTEST_MAIN(BackendTest)
#include "test_backend.moc"
