#include <QtTest/QtTest>
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>

#include "layout/KeyResolver.h"
#include "layout/KeySymbols.h"
#include "layout/LayoutModel.h"

class LayoutTest : public QObject {
    Q_OBJECT

private slots:
    void loadsClassicTkl();
    void keyRoles();
    void acceptsExplicitRole();
    void failsOnInvalid();
    void failsOnMissing();
    void rejectsUnsafeLayouts();
    void sharedActionTable();
    void charResolution();
};

static QString layoutPath() {
#ifdef OSK_TEST_DATA_DIR
    const QString path = QDir(QStringLiteral(OSK_TEST_DATA_DIR)).filePath("classic-tkl.json");
    if (QFileInfo::exists(path)) return QFileInfo(path).absoluteFilePath();
#endif
    return {};
}

static QJsonObject layoutObject() {
    const QString path = layoutPath();
    if (path.isEmpty()) return {};
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return {};
    return QJsonDocument::fromJson(f.readAll()).object();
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

void LayoutTest::keyRoles() {
    const QString path = layoutPath();
    QVERIFY2(!path.isEmpty(), "Could not locate classic-tkl.json for test");
    QString err;
    auto model = osk::layout::LayoutModel::loadFromFile(path, &err);
    QVERIFY2(model.has_value(), qPrintable(QString("Load failed: %1").arg(err)));

    auto roleOf = [&](const QString& id) {
        for (const auto& key : model->keys) {
            if (key.id == id) return key.role;
        }
        return osk::layout::KeyRole::None;
    };
    using R = osk::layout::KeyRole;
    QVERIFY(roleOf(QStringLiteral("lshift")) == R::Shift);
    QVERIFY(roleOf(QStringLiteral("rshift")) == R::Shift);
    QVERIFY(roleOf(QStringLiteral("lctrl")) == R::Ctrl);
    QVERIFY(roleOf(QStringLiteral("rctrl")) == R::Ctrl);
    QVERIFY(roleOf(QStringLiteral("lalt")) == R::Alt);
    QVERIFY(roleOf(QStringLiteral("ralt")) == R::Alt);
    QVERIFY(roleOf(QStringLiteral("lwin")) == R::Super);
    QVERIFY(roleOf(QStringLiteral("rwin")) == R::Super);
    QVERIFY(roleOf(QStringLiteral("capslock")) == R::CapsLock);
    QVERIFY(roleOf(QStringLiteral("scrolllock")) == R::ScrollLock);
    QVERIFY(roleOf(QStringLiteral("a")) == R::None);

    // The right Alt key must bracket with the right-side keysym, not Alt_L.
    bool foundRalt = false;
    for (const auto& key : model->keys) {
        if (key.id != QStringLiteral("ralt")) continue;
        foundRalt = true;
        QCOMPARE(key.action, QStringLiteral("Alt_R"));
        QCOMPARE(osk::layout::keysymForAction(key.action), 0xffea);
    }
    QVERIFY(foundRalt);
}

void LayoutTest::acceptsExplicitRole() {
    QJsonObject root = layoutObject();
    QVERIFY(!root.isEmpty());
    QJsonArray keys = root.value("keys").toArray();

    int raltIndex = -1;
    for (int i = 0; i < keys.size(); ++i) {
        if (keys.at(i).toObject().value("id").toString() == QStringLiteral("ralt")) raltIndex = i;
    }
    QVERIFY(raltIndex >= 0);

    // A custom id works when the layout gives it an explicit role.
    QJsonObject ralt = keys.at(raltIndex).toObject();
    ralt["id"] = QStringLiteral("altgr");
    ralt["role"] = QStringLiteral("alt");
    keys.replace(raltIndex, ralt);
    root["keys"] = keys;

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath("custom-role.json");
    QFile f(path);
    QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
    f.write(QJsonDocument(root).toJson());
    f.close();

    QString err;
    auto model = osk::layout::LayoutModel::loadFromFile(path, &err);
    QVERIFY2(model.has_value(), qPrintable(QString("Load failed: %1").arg(err)));
    bool found = false;
    for (const auto& key : model->keys) {
        if (key.id == QStringLiteral("altgr")) {
            found = true;
            QVERIFY(key.role == osk::layout::KeyRole::Alt);
        }
    }
    QVERIFY(found);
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
    int raltIndex = -1;
    for (int i = 0; i < keys.size(); ++i) {
        if (keys.at(i).toObject().value("id").toString() == QStringLiteral("ralt")) raltIndex = i;
    }
    QVERIFY(raltIndex >= 0);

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

    // Degenerate but positive geometry: usable on paper, but the window scale is
    // pixels-per-unit, so a near-zero key would make it unbounded.
    {
        QJsonObject k = keys.at(0).toObject();
        k["w"] = 1e-6;
        k["h"] = 1e-6;
        QJsonArray bad = keys;
        bad.replace(0, k);
        QJsonObject r = root;
        r["keys"] = bad;
        expectRejected("degenerate-geometry.json", r);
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

    // Action name outside the shared table.
    {
        QJsonObject k = keys.at(0).toObject();
        k["kind"] = QStringLiteral("action");
        k["action"] = QStringLiteral("Not_An_Action");
        QJsonArray bad = keys;
        bad.replace(0, k);
        QJsonObject r = root;
        r["keys"] = bad;
        expectRejected("unknown-action.json", r);
    }

    // Role name outside the allowed set.
    {
        QJsonObject k = keys.at(raltIndex).toObject();
        k["role"] = QStringLiteral("hyper");
        QJsonArray bad = keys;
        bad.replace(raltIndex, k);
        QJsonObject r = root;
        r["keys"] = bad;
        expectRejected("unknown-role.json", r);
    }

    // Role that does not fit the key kind (modifier role on an action key).
    {
        QJsonObject k = keys.at(0).toObject();
        k["role"] = QStringLiteral("alt");
        QJsonArray bad = keys;
        bad.replace(0, k);
        QJsonObject r = root;
        r["keys"] = bad;
        expectRejected("role-kind-mismatch.json", r);
    }

    // Role that does not match the action.
    {
        QJsonObject k = keys.at(raltIndex).toObject();
        k["role"] = QStringLiteral("ctrl");
        QJsonArray bad = keys;
        bad.replace(raltIndex, k);
        QJsonObject r = root;
        r["keys"] = bad;
        expectRejected("role-action-mismatch.json", r);
    }

    // Role must be a string.
    {
        QJsonObject k = keys.at(raltIndex).toObject();
        k["role"] = 7;
        QJsonArray bad = keys;
        bad.replace(raltIndex, k);
        QJsonObject r = root;
        r["keys"] = bad;
        expectRejected("role-not-string.json", r);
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

void LayoutTest::sharedActionTable() {
    struct Expected {
        const char* action;
        int keysym;
        bool layoutAction;
    };
    const Expected expected[] = {
        {"Return", 0xff0d, true},
        {"BackSpace", 0xff08, true},
        {"Tab", 0xff09, true},
        {"Escape", 0xff1b, true},
        {"space", 0x0020, true},
        {"Space", 0x0020, false}, // backend alias only
        {"Shift_L", 0xffe1, true},
        {"Shift_R", 0xffe2, true},
        {"Control_L", 0xffe3, true},
        {"Control_R", 0xffe4, true},
        {"Alt_L", 0xffe9, true},
        {"Alt_R", 0xffea, true},
        {"Super_L", 0xffeb, true},
        {"Super_R", 0xffec, true},
        {"Caps_Lock", 0xffe5, true},
        {"Num_Lock", 0, true}, // validation-only
        {"Scroll_Lock", 0xff14, true},
        {"Menu", 0xff67, true},
        {"Print", 0xff61, true},
        {"Pause", 0xff13, true},
        {"F1", 0xffbe, true},
        {"F2", 0xffbf, true},
        {"F3", 0xffc0, true},
        {"F4", 0xffc1, true},
        {"F5", 0xffc2, true},
        {"F6", 0xffc3, true},
        {"F7", 0xffc4, true},
        {"F8", 0xffc5, true},
        {"F9", 0xffc6, true},
        {"F10", 0xffc7, true},
        {"F11", 0xffc8, true},
        {"F12", 0xffc9, true},
        {"Insert", 0xff63, true},
        {"Delete", 0xffff, true},
        {"Home", 0xff50, true},
        {"End", 0xff57, true},
        {"Prior", 0xff55, true},
        {"Next", 0xff56, true},
        {"Up", 0xff52, true},
        {"Down", 0xff54, true},
        {"Left", 0xff51, true},
        {"Right", 0xff53, true},
    };
    for (const auto& e : expected) {
        const QString action = QString::fromLatin1(e.action);
        QCOMPARE(osk::layout::keysymForAction(action), e.keysym);
        QCOMPARE(osk::layout::isKnownAction(action), e.layoutAction);
    }
    QCOMPARE(osk::layout::keysymForAction(QStringLiteral("Nope")), 0);
    QVERIFY(!osk::layout::isKnownAction(QStringLiteral("Nope")));
}

void LayoutTest::charResolution() {
    using osk::layout::CharKeyInput;
    using osk::layout::resolveCharKeysym;

    const auto check = [](const CharKeyInput& key, bool shift, bool caps,
                          unsigned int keysym, const QString& text) {
        const auto r = resolveCharKeysym(key, shift, caps);
        QVERIFY2(r.valid, qPrintable(r.reason));
        QCOMPARE(r.keysym, keysym);
        QCOMPARE(r.text, text);
        QVERIFY(!r.unsupported);
    };

    const CharKeyInput letterA{QStringLiteral("a"), QStringLiteral("A"), QStringLiteral("a"), {}, {}};
    check(letterA, false, false, 0x61u, QStringLiteral("a"));
    check(letterA, true, false, 0x41u, QStringLiteral("A"));
    check(letterA, false, true, 0x41u, QStringLiteral("A"));
    check(letterA, true, true, 0x61u, QStringLiteral("a")); // Shift+Caps -> lowercase

    // The declared symbol wins when it is a letter, even if it differs from the label.
    const CharKeyInput differing{QStringLiteral("a"), QStringLiteral("A"), QStringLiteral("b"), {}, {}};
    check(differing, false, false, 0x62u, QStringLiteral("b"));
    check(differing, true, false, 0x42u, QStringLiteral("B"));
    check(differing, false, true, 0x42u, QStringLiteral("B"));
    check(differing, true, true, 0x62u, QStringLiteral("b"));

    // Non-ASCII letters stay in the Latin-1 keysym range.
    const CharKeyInput letterEAcute{QStringLiteral("eacute"), QStringLiteral("\u00c9"), QStringLiteral("\u00e9"), {}, {}};
    check(letterEAcute, false, false, 0xe9u, QStringLiteral("\u00e9"));
    check(letterEAcute, true, false, 0xc9u, QStringLiteral("\u00c9"));

    // Two-symbol keys: Shift selects the secondary label, Caps does not matter.
    const CharKeyInput digit1{QStringLiteral("1"), QStringLiteral("1"), QStringLiteral("1"),
                              QStringLiteral("!"), {}};
    check(digit1, false, false, 0x31u, QStringLiteral("1"));
    check(digit1, true, false, 0x21u, QStringLiteral("!"));
    check(digit1, false, true, 0x31u, QStringLiteral("1"));
    check(digit1, true, true, 0x21u, QStringLiteral("!"));

    // Empty symbol falls back to the label; the action "space" supplies a space symbol.
    const CharKeyInput digit1NoSymbol{QStringLiteral("1"), QStringLiteral("1"), {},
                                      QStringLiteral("!"), {}};
    check(digit1NoSymbol, false, false, 0x31u, QStringLiteral("1"));
    const CharKeyInput space{QStringLiteral("space"), {}, {}, {}, QStringLiteral("space")};
    check(space, false, false, 0x20u, QStringLiteral(" "));

    // Symbols above Latin-1 use the X11 Unicode keysym range.
    const CharKeyInput euro{QStringLiteral("euro"), QStringLiteral("\u20ac"), QStringLiteral("\u20ac"), {}, {}};
    check(euro, false, false, 0x01000000u | 0x20acu, QStringLiteral("\u20ac"));

    const auto empty = resolveCharKeysym(CharKeyInput{QStringLiteral("empty"), {}, {}, {}, {}}, false, false);
    QVERIFY(!empty.valid);
    QVERIFY(empty.unsupported);
    QVERIFY(empty.reason.contains(QStringLiteral("empty")));

    const auto multi = resolveCharKeysym(
        CharKeyInput{QStringLiteral("multi"), {}, QStringLiteral("ab"), {}, {}}, false, false);
    QVERIFY(!multi.valid);
    QVERIFY(multi.unsupported);
    QVERIFY(multi.reason.contains(QStringLiteral("multi")));

    // Control-range code points have no keysym; they must be rejected, not encoded as
    // 0x01000000 | codepoint.
    for (char32_t cp : {U'\u0001', U'\u001b', U'\u007f', U'\u0085'}) {
        const QString ch = QString::fromUcs4(&cp, 1);
        const auto r = resolveCharKeysym(CharKeyInput{QStringLiteral("ctrl"), ch, {}, {}, {}},
                                         false, false);
        QVERIFY2(!r.valid, qPrintable(QString("accepted U+%1").arg(static_cast<uint>(cp), 4, 16, QLatin1Char('0'))));
        QVERIFY(r.unsupported);
    }
}

QTEST_MAIN(LayoutTest)
#include "test_layout.moc"
