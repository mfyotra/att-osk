#include <QtTest>

#include "backend/PressBinding.h"
#include "backend/interface/BracketTracker.h"
#include "backend/interface/InputBackend.h"

using osk::backend::BackendCapabilities;
using osk::backend::BracketTracker;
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
    void bracketOverlapKeepsTheSharedModifier();
    void bracketReleaseIsPerKey();
    void bracketReleaseAllReleasesEverythingOnce();
    void bracketUnresolvableModifierIsSkipped();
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

namespace {

// Records bracket injections so the bookkeeping can be checked without a display.
struct BracketLog {
    struct Event {
        unsigned int bit = 0;
        unsigned long code = 0;
        bool press = false;
    };

    QList<Event> events;
    bool failNext = false;

    BracketTracker::Inject inject() {
        return [this](BracketTracker::Bit bit, unsigned long code, bool press) {
            if (failNext) {
                failNext = false;
                return false;
            }
            events.append(Event{static_cast<unsigned int>(bit), code, press});
            return true;
        };
    }

    int downs(unsigned int bit) const {
        int n = 0;
        for (const auto& e : events) {
            if (e.press && e.bit == bit) ++n;
        }
        return n;
    }
    int ups(unsigned int bit) const {
        int n = 0;
        for (const auto& e : events) {
            if (!e.press && e.bit == bit) ++n;
        }
        return n;
    }
};

unsigned long resolveCode(BracketTracker::Bit bit) {
    switch (bit) {
    case BracketTracker::Shift: return 50;
    case BracketTracker::Ctrl: return 37;
    case BracketTracker::Alt: return 64;
    case BracketTracker::Super: return 133;
    }
    return 0;
}

} // namespace

// Two target keys down at once: the second key must not release the first key's modifier.
void BackendTest::bracketOverlapKeepsTheSharedModifier() {
    BracketLog log;
    BracketTracker brackets;

    brackets.press(QStringLiteral("a"), BracketTracker::Shift, resolveCode, log.inject());
    brackets.press(QStringLiteral("b"), BracketTracker::Shift, resolveCode, log.inject());
    QCOMPARE(log.downs(BracketTracker::Shift), 1); // already down: not pressed twice
    QCOMPARE(brackets.count(BracketTracker::Shift), 2);

    brackets.release(QStringLiteral("b"), log.inject());
    QCOMPARE(log.ups(BracketTracker::Shift), 0); // a still holds it
    QCOMPARE(brackets.count(BracketTracker::Shift), 1);

    brackets.release(QStringLiteral("a"), log.inject());
    QCOMPARE(log.ups(BracketTracker::Shift), 1);
    QCOMPARE(brackets.count(BracketTracker::Shift), 0);
    QVERIFY(!brackets.isDown(BracketTracker::Shift));
}

// A key pressed without a modifier must not release a modifier held by another key, and a
// bracket engaged for a key stays owned by that key even if the UI state changes later.
void BackendTest::bracketReleaseIsPerKey() {
    BracketLog log;
    BracketTracker brackets;

    brackets.press(QStringLiteral("a"), BracketTracker::Shift, resolveCode, log.inject());
    brackets.press(QStringLiteral("b"), 0, resolveCode, log.inject());
    QVERIFY(brackets.hasHeldKey(QStringLiteral("a")));
    QVERIFY(!brackets.hasHeldKey(QStringLiteral("b")));

    brackets.release(QStringLiteral("b"), log.inject());
    QCOMPARE(log.ups(BracketTracker::Shift), 0);
    QVERIFY(brackets.isDown(BracketTracker::Shift));

    // The UI has meanwhile unlatched Shift; the release must still come from the recorded
    // press, not from the current state.
    brackets.release(QStringLiteral("a"), log.inject());
    QCOMPARE(log.ups(BracketTracker::Shift), 1);
    QVERIFY(!brackets.isDown(BracketTracker::Shift));

    // A release for a key that was never bracketed does nothing.
    brackets.release(QStringLiteral("a"), log.inject());
    QCOMPARE(log.ups(BracketTracker::Shift), 1);
}

void BackendTest::bracketReleaseAllReleasesEverythingOnce() {
    BracketLog log;
    BracketTracker brackets;

    const unsigned int both = BracketTracker::Shift | BracketTracker::Ctrl;
    brackets.press(QStringLiteral("a"), both, resolveCode, log.inject());
    QCOMPARE(log.downs(BracketTracker::Shift), 1);
    QCOMPARE(log.downs(BracketTracker::Ctrl), 1);

    brackets.releaseAll(log.inject());
    QCOMPARE(log.ups(BracketTracker::Shift), 1);
    QCOMPARE(log.ups(BracketTracker::Ctrl), 1);
    QVERIFY(!brackets.isDown(BracketTracker::Shift));
    QVERIFY(!brackets.isDown(BracketTracker::Ctrl));
    QVERIFY(!brackets.hasHeldKey(QStringLiteral("a")));

    // A second release-all must not invent another release.
    brackets.releaseAll(log.inject());
    QCOMPARE(log.ups(BracketTracker::Shift), 1);
    QCOMPARE(log.ups(BracketTracker::Ctrl), 1);
}

void BackendTest::bracketUnresolvableModifierIsSkipped() {
    BracketLog log;
    BracketTracker brackets;

    const auto unresolvable = [](BracketTracker::Bit) -> unsigned long { return 0; };
    brackets.press(QStringLiteral("a"), BracketTracker::Alt, unresolvable, log.inject());
    QCOMPARE(log.events.size(), 0);
    QVERIFY(!brackets.isDown(BracketTracker::Alt));
    QVERIFY(!brackets.hasHeldKey(QStringLiteral("a")));

    brackets.release(QStringLiteral("a"), log.inject());
    QCOMPARE(log.events.size(), 0);

    // A failed injection is treated the same way: nothing is remembered, nothing released.
    log.failNext = true;
    brackets.press(QStringLiteral("b"), BracketTracker::Shift, resolveCode, log.inject());
    QVERIFY(!brackets.isDown(BracketTracker::Shift));
    QVERIFY(!brackets.hasHeldKey(QStringLiteral("b")));
}

QTEST_MAIN(BackendTest)
#include "test_backend.moc"
