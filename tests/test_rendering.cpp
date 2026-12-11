#include <QtTest/QtTest>
#include <QAbstractButton>
#include <QApplication>
#include <QDir>
#include <QFileInfo>
#include <QFontMetrics>
#include <QImage>
#include <QLabel>
#include <QScreen>
#include <QTemporaryDir>

#include <algorithm>
#include <cmath>

#include "layout/LayoutModel.h"
#include "settings/SettingsManager.h"
#include "ui/KeyboardWindow.h"

class RenderingTest : public QObject {
    Q_OBJECT

private slots:
    void initTestCase();
    void renderingChecks();
    void clampsSavedGeometry();
    void stateColorsAndSummary();
    void highContrastPalette();

private:
    QTemporaryDir m_configDir;
};

void RenderingTest::initTestCase() {
    // Keep the test hermetic: KeyboardWindow owns a SettingsManager that would otherwise
    // write to the real ~/.config/att-osk.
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

static bool hasColor(const QImage& img, QRgb rgb, int tol = 0) {
    for (int y = 0; y < img.height(); ++y) {
        for (int x = 0; x < img.width(); ++x) {
            const QRgb p = img.pixel(x, y);
            if (std::abs(qRed(p) - qRed(rgb)) <= tol &&
                std::abs(qGreen(p) - qGreen(rgb)) <= tol &&
                std::abs(qBlue(p) - qBlue(rgb)) <= tol) return true;
        }
    }
    return false;
}

void RenderingTest::renderingChecks() {
    const QString path = layoutPath();
    QVERIFY2(!path.isEmpty(), "Could not locate classic-tkl.json for rendering test");
    QString err;
    auto model = osk::layout::LayoutModel::loadFromFile(path, &err);
    QVERIFY2(model.has_value(), qPrintable(QString("Load failed: %1").arg(err)));

    osk::ui::KeyboardWindow win(*model);
    win.show();
    QVERIFY(QTest::qWaitForWindowExposed(&win));

    // Ensure deterministic state: shift off
    win.setShiftActiveForTest(false);

    // Assistive technology: every key has a name and description; modifier and lock keys
    // expose a checkable button whose checked state follows the controller.
    QString shiftId;
    for (const auto& key : model->keys) {
        if (key.role == osk::layout::KeyRole::Shift) { shiftId = key.id; break; }
    }
    QVERIFY(!shiftId.isEmpty());
    QWidget* shiftWidget = nullptr;
    int keyCount = 0;
    for (auto* w : win.findChildren<QWidget*>()) {
        const QVariant keyId = w->property("oskKeyId");
        if (!keyId.isValid()) continue;
        ++keyCount;
        QVERIFY2(!w->accessibleName().isEmpty(),
                 qPrintable(QStringLiteral("No accessible name for key '%1'").arg(keyId.toString())));
        QVERIFY2(!w->accessibleDescription().isEmpty(),
                 qPrintable(QStringLiteral("No accessible description for key '%1'").arg(keyId.toString())));
        if (keyId.toString() == shiftId) shiftWidget = w;
    }
    QCOMPARE(keyCount, static_cast<int>(model->keys.size()));
    QVERIFY(shiftWidget);
    auto* shiftButton = qobject_cast<QAbstractButton*>(shiftWidget);
    QVERIFY(shiftButton);
    QVERIFY(shiftButton->isCheckable());
    QVERIFY(!shiftButton->isChecked());
    win.setShiftActiveForTest(true);
    QVERIFY(shiftButton->isChecked());
    win.setShiftActiveForTest(false);
    QVERIFY(!shiftButton->isChecked());

    // Activating through the button interface (what a screen reader's press action uses)
    // types the key: each activation advances the sticky-modifier cycle.
    shiftButton->click();
    QVERIFY(shiftButton->isChecked());  // latched
    shiftButton->click();
    QVERIFY(shiftButton->isChecked());  // locked
    shiftButton->click();
    QVERIFY(!shiftButton->isChecked()); // off

    const double minScale = win.minScale();
    const double thresh = win.stackedThresholdScale();
    const double defScale = win.defaultScale();
    const int hys = osk::ui::KeyboardWindow::kHysteresisPx;
    const int pad = osk::ui::KeyboardWindow::kKeyPaddingPx;
    const int gap = osk::ui::KeyboardWindow::kLineGapPx;

    auto setForScale = [&](double scale, const char* tag) {
        // Effective scale cannot go below minScale due to minimum window size clamp.
        const double eff = std::max(scale, minScale);
        const int keyAreaH = static_cast<int>(std::lround(win.totalKeyHeightU() * eff));
        const int cw = static_cast<int>(std::lround(win.totalKeyWidthU() * eff));
        const int ch = keyAreaH + osk::ui::KeyboardWindow::kLegendHeightPx;
        win.resize(cw, ch);
        QApplication::processEvents();
        win.forceLayoutUpdate();
        QApplication::processEvents();
        qInfo("size[%s req=%.3f]: client=%dx%d scale=%.3f compact=%d fontPx=%d minClient=%dx%d defaultClient=%dx%d thresh=%.3f minScale=%.3f defaultScale=%.3f",
              tag, scale, cw, ch, win.currentScale(), (int)win.isCompactMode(), win.globalFontPixelSize(),
              win.minClientWidth(), win.minClientHeight(), win.defaultClientWidth(), win.defaultClientHeight(),
              thresh, minScale, defScale);
    };
    Q_UNUSED(defScale);

    // Derive thresholds from the window's own measurement. The test used to re-derive the
    // font formula with a different family and without the Medium weight, so on some fonts
    // its "stacked fits" boundary disagreed with the window's and the expectations flipped.
    auto needAt = [&](double scale) {
        return static_cast<double>(win.stackedNeedPxForScale(scale)); // 1u key height needed
    };

    // The window starts non-compact, so at the minimum it is compact only when stacking
    // cannot fit there at all (the canStack check has no history to fall back on).
    const bool minCompact = minScale + 0.01 < needAt(minScale);

    // A scale strictly below the hysteresis band is compact regardless of prior state.
    double justBelow = minScale;
    bool haveCompact = false;
    for (double s = minScale; s <= minScale + 60.0; s += 0.25) {
        if (s <= needAt(s) - hys - 0.5) { justBelow = s; haveCompact = true; }
    }
    if (!haveCompact) justBelow = minScale;

    // A scale strictly above the hysteresis band is stacked regardless of prior state.
    double justAbove = std::max(thresh + hys + 1.0, minScale + 6.0);
    for (double s = minScale; s <= minScale + 120.0; s += 0.25) {
        if (s >= needAt(s) + hys + 0.5) { justAbove = s; break; }
    }

    double def = defScale;
    for (double s = std::max(def, justAbove); s <= def + 40.0; s += 0.25) {
        if (s >= needAt(s) + hys + 0.5) { def = s; break; }
    }
    if (def < justAbove) def = justAbove;

    struct Shot { QString name; double scale; bool compactExpected; };
    QVector<Shot> shots = {{"min", minScale, minCompact}};
    if (haveCompact && !(minCompact && qFuzzyCompare(justBelow, minScale)))
        shots.push_back({"below", justBelow, true});
    shots.push_back({"above", justAbove, false});
    shots.push_back({"default", def, false});

    QDir outDir(QDir(QCoreApplication::applicationDirPath()).filePath("../screenshots"));
    if (!outDir.exists()) outDir.mkpath(QStringLiteral("."));

    for (const auto& shot : shots) {
        QVERIFY2(shot.scale >= minScale - 0.01, "shot scale below minimum");

        setForScale(shot.scale, qPrintable(shot.name));
        QCOMPARE(win.isCompactMode(), shot.compactExpected);

        const QFont font = win.globalFont();
        const int fontPx = win.globalFontPixelSize();
        QVERIFY(fontPx > 0);
        QCOMPARE(font.pixelSize(), fontPx);
        QFontMetrics fm(font);
        const int lh = fm.height();

        // Check every key
        for (const auto& key : model->keys) {
            const auto rect = win.keyRect(key.id);
            QVERIFY2(rect.w > 0 && rect.h > 0, qPrintable(QString("zero rect for %1 at %2").arg(key.id, shot.name)));

            const QStringList lines = win.currentDisplayLines(key.id);
            if (shot.compactExpected) {
                QCOMPARE(lines.size(), 1);
            } else {
                QVERIFY(lines.size() == 1 || lines.size() == 2);
                if (key.hasSecondaryLabel()) QCOMPARE(lines.size(), 2);
            }

            // Every label uses exactly the same font size (global) - verify via global font used
            for (const QString& line : lines) {
                const int tw = fm.horizontalAdvance(line);
                QVERIFY2(tw <= rect.w - 2 * pad,
                         qPrintable(QString("text width overflow key=%1 mode=%2 tw=%3 rectw=%4 pad=%5 text='%6'")
                                    .arg(key.id, shot.name).arg(tw).arg(rect.w).arg(pad).arg(line)));
                QVERIFY2(lh <= rect.h - 2 * pad,
                         qPrintable(QString("line height overflow key=%1 mode=%2 lh=%3 recth=%4")
                                    .arg(key.id, shot.name).arg(lh).arg(rect.h)));
            }

            if (!shot.compactExpected && lines.size() == 2) {
                // Stacked: gap >= 2px and both lines fully inside with padding (block fits)
                const int blockH = lh + gap + lh;
                QVERIFY2(rect.h >= blockH + 2 * pad,
                         qPrintable(QString("stack block overflow key=%1 recth=%2 need=%3")
                                    .arg(key.id).arg(rect.h).arg(blockH + 2 * pad)));
                QVERIFY2(gap >= 2, "gap must be >= 2");
                // lines do not overlap given block layout (lh + gap)
            }
        }

        // Screenshot without shift
        win.setShiftActiveForTest(false);
        QApplication::processEvents();
        QPixmap pm = win.grab();
        QVERIFY(!pm.isNull());
        const QString p1 = outDir.filePath(QString("tkl_%1_noshift.png").arg(shot.name));
        QVERIFY2(pm.save(p1), qPrintable(QString("save failed: %1").arg(p1)));

        // With shift active
        win.setShiftActiveForTest(true);
        QApplication::processEvents();
        const QStringList eightLines = win.currentDisplayLines(QStringLiteral("8"));
        if (shot.compactExpected) {
            QCOMPARE(eightLines.size(), 1);
            QCOMPARE(eightLines.first(), QString("*"));
        } else {
            QCOMPARE(eightLines.size(), 2);
            QCOMPARE(eightLines.first(), QString("*")); // shifted/secondary emphasized (top)
        }
        // Letters uppercase under shift (no caps)
        const QStringList qLines = win.currentDisplayLines(QStringLiteral("q"));
        QCOMPARE(qLines.size(), 1);
        QCOMPARE(qLines.first(), QString("Q"));

        QPixmap pmShift = win.grab();
        const QString p2 = outDir.filePath(QString("tkl_%1_shift.png").arg(shot.name));
        QVERIFY2(pmShift.save(p2), qPrintable(QString("save failed: %1").arg(p2)));

        // Visual sanity on screenshots (sample): the surfaces use the active palette.
        // Derive the expected colours instead of hardcoding them; a stale dark constant can
        // match antialiased text pixels and pass even when the theme is completely different.
        const QImage img = pm.toImage();
        const QColor keySurface = win.palette().color(QPalette::Button);
        const QColor windowSurface = win.palette().color(QPalette::Window);
        QVERIFY2(hasColor(img, keySurface.rgb(), 2),
                 qPrintable(QStringLiteral("key background %1 not found").arg(keySurface.name())));
        QVERIFY2(hasColor(img, windowSurface.rgb(), 2),
                 qPrintable(QStringLiteral("window background %1 not found").arg(windowSurface.name())));

        // restore shift off for next iteration
        win.setShiftActiveForTest(false);
    }

    // Mode switch at expected size: force history for determinism, then verify.
    setForScale(def, "prep-stacked");
    if (haveCompact) {
        setForScale(justBelow, "below-final");
        QVERIFY(win.isCompactMode());
    } else if (!minCompact) {
        qInfo("no compact scale at or above the minimum; compact mode is unreachable here");
    } else {
        qInfo("compact mode is only exercised at the minimum size for this font");
    }
    setForScale(minScale, "prep-compact");
    setForScale(justAbove, "above-final");
    QVERIFY(!win.isCompactMode());
    // Also verify default is stacked
    setForScale(def, "default-final");
    QVERIFY(!win.isCompactMode());
}

void RenderingTest::clampsSavedGeometry() {
    const QString path = layoutPath();
    QVERIFY2(!path.isEmpty(), "Could not locate classic-tkl.json for geometry test");
    QString err;
    auto model = osk::layout::LayoutModel::loadFromFile(path, &err);
    QVERIFY2(model.has_value(), qPrintable(QString("Load failed: %1").arg(err)));

    osk::settings::SettingsManager settings;
    // A saved position far off-screen and a size larger than the test screen.
    settings.saveWindowGeometry(QPoint(1000000, 1000000), QSize(2000, 2000));

    osk::ui::KeyboardWindow win(*model, nullptr, &settings);
    win.show();
    QVERIFY(win.isVisible());
    QApplication::processEvents();

    QScreen* screen = win.screen();
    QVERIFY(screen);
    const QRect avail = screen->availableGeometry();
    QVERIFY(!avail.isEmpty());

    // Size is bounded to the screen, then raised to the minimum the layout needs.
    const QSize expected = win.size().boundedTo(avail.size()).expandedTo(win.minimumSize());
    QCOMPARE(win.size(), expected);

    // The drag bar stays reachable: the window starts inside the available area.
    QVERIFY(win.pos().x() >= avail.left());
    QVERIFY(win.pos().y() >= avail.top());
    QVERIFY(win.pos().x() < avail.left() + avail.width());
    QVERIFY(win.pos().y() < avail.top() + avail.height());

    // Leave a sane geometry behind for any later use of the same config root.
    settings.saveWindowGeometry(QPoint(100, 100), QSize(800, 300));
}

namespace {

qreal channelLuminance(qreal channel) {
    return channel <= 0.04045 ? channel / 12.92 : std::pow((channel + 0.055) / 1.055, 2.4);
}

qreal relativeLuminance(const QColor& color) {
    return 0.2126 * channelLuminance(color.redF())
         + 0.7152 * channelLuminance(color.greenF())
         + 0.0722 * channelLuminance(color.blueF());
}

qreal contrastRatio(const QColor& a, const QColor& b) {
    const qreal la = relativeLuminance(a);
    const qreal lb = relativeLuminance(b);
    return (std::max(la, lb) + 0.05) / (std::min(la, lb) + 0.05);
}

// Restores the application palette however the test leaves.
struct PaletteGuard {
    QPalette saved = QApplication::palette();
    ~PaletteGuard() { QApplication::setPalette(saved); }
};

} // namespace

// Sticky and locked modifiers used to share the palette Highlight colour, so the two states
// looked identical. They now use distinct accents (amber, dashed border / green, thick
// border) and the legend bar names the active states in text, which is the fallback that
// does not depend on colour vision at all.
void RenderingTest::stateColorsAndSummary() {
    const QString path = layoutPath();
    QVERIFY2(!path.isEmpty(), "Could not locate classic-tkl.json for rendering test");
    QString err;
    auto model = osk::layout::LayoutModel::loadFromFile(path, &err);
    QVERIFY2(model.has_value(), qPrintable(QString("Load failed: %1").arg(err)));

    osk::ui::KeyboardWindow win(*model);
    win.show();
    QVERIFY(QTest::qWaitForWindowExposed(&win));

    QString shiftId;
    for (const auto& key : model->keys) {
        if (key.role == osk::layout::KeyRole::Shift) { shiftId = key.id; break; }
    }
    QVERIFY(!shiftId.isEmpty());

    QWidget* shiftWidget = nullptr;
    for (auto* w : win.findChildren<QWidget*>()) {
        const QVariant keyId = w->property("oskKeyId");
        if (keyId.isValid() && keyId.toString() == shiftId) { shiftWidget = w; break; }
    }
    QVERIFY2(shiftWidget, "shift key widget not found");
    auto* shiftButton = qobject_cast<QAbstractButton*>(shiftWidget);
    QVERIFY(shiftButton);

    auto* summary = win.findChild<QLabel*>(QStringLiteral("oskStateSummary"));
    QVERIFY2(summary, "state summary label not found");

    // Off: nothing latched or locked, so the summary is empty.
    win.setShiftActiveForTest(false);
    QVERIFY2(summary->text().isEmpty(),
             qPrintable(QStringLiteral("summary should be empty, got '%1'").arg(summary->text())));

    const QColor button = win.palette().color(QPalette::Button);
    const QColor amber(0xE6, 0xA7, 0x00);
    const QColor green(0x2F, 0x9E, 0x44);
    auto blend = [](const QColor& from, const QColor& to, qreal amount) {
        return QColor::fromRgbF(from.redF() * (1.0 - amount) + to.redF() * amount,
                                from.greenF() * (1.0 - amount) + to.greenF() * amount,
                                from.blueF() * (1.0 - amount) + to.blueF() * amount);
    };
    const QColor latchedFill = blend(button, amber, 0.55);
    const QColor lockedFill = blend(button, green, 0.55);

    // Sticky: amber fill, and the summary names the state.
    win.setShiftActiveForTest(true);
    QApplication::processEvents();
    QVERIFY2(summary->text().contains(QStringLiteral("Sticky")),
             qPrintable(QStringLiteral("summary lacks Sticky: '%1'").arg(summary->text())));
    QVERIFY2(summary->text().contains(QStringLiteral("Shift")),
             qPrintable(QStringLiteral("summary lacks Shift: '%1'").arg(summary->text())));
    const QImage latchedImg = shiftWidget->grab().toImage();
    QVERIFY2(hasColor(latchedImg, latchedFill.rgb(), 12),
             "sticky key surface is not amber-tinted");

    // Locked: the next press moves the modifier to locked; green, visibly different.
    shiftButton->click();
    QApplication::processEvents();
    QVERIFY2(summary->text().contains(QStringLiteral("Locked")),
             qPrintable(QStringLiteral("summary lacks Locked: '%1'").arg(summary->text())));
    const QImage lockedImg = shiftWidget->grab().toImage();
    QVERIFY2(hasColor(lockedImg, lockedFill.rgb(), 12),
             "locked key surface is not green-tinted");
    QVERIFY2(!hasColor(lockedImg, latchedFill.rgb(), 8),
             "locked key still looks like the sticky key");

    // The text on the tinted surface must stay readable (WCAG AA for body text). The key
    // picks the better of the two declared text colours by contrast ratio.
    const qreal textContrast =
        std::max(contrastRatio(lockedFill, win.palette().color(QPalette::ButtonText)),
                 contrastRatio(lockedFill, win.palette().color(QPalette::HighlightedText)));
    QVERIFY2(textContrast >= 4.5,
             qPrintable(QStringLiteral("locked text contrast %1:1 is below 4.5:1")
                            .arg(textContrast, 0, 'f', 2)));

    // Back to off so the helper's state does not leak into another test.
    shiftButton->click();
}

// The keys and the legend are drawn from the current palette and the text colour is chosen
// by contrast ratio. A high-contrast palette is the case the docs list as untested, so check
// the outcome: text on a key surface must still reach the WCAG AA body-text ratio (4.5:1)
// even when the declared ButtonText would be unreadable there.
void RenderingTest::highContrastPalette() {
    const QString path = layoutPath();
    QVERIFY2(!path.isEmpty(), "Could not locate classic-tkl.json for rendering test");
    QString err;
    auto model = osk::layout::LayoutModel::loadFromFile(path, &err);
    QVERIFY2(model.has_value(), qPrintable(QString("Load failed: %1").arg(err)));

    const PaletteGuard guard;
    const QColor black(0, 0, 0);
    const QColor unreadable(0x10, 0x10, 0x10); // ratio ~1.1:1 on black
    QPalette highContrast;
    highContrast.setColor(QPalette::Window, black);
    highContrast.setColor(QPalette::WindowText, Qt::white);
    highContrast.setColor(QPalette::Base, black);
    highContrast.setColor(QPalette::Text, Qt::white);
    highContrast.setColor(QPalette::Button, black);
    highContrast.setColor(QPalette::ButtonText, unreadable);
    highContrast.setColor(QPalette::Highlight, QColor(0x00, 0xc8, 0xff));
    highContrast.setColor(QPalette::HighlightedText, black);
    highContrast.setColor(QPalette::Mid, QColor(0x40, 0x40, 0x40));
    QApplication::setPalette(highContrast);

    osk::ui::KeyboardWindow win(*model);
    win.show();
    QVERIFY(QTest::qWaitForWindowExposed(&win));

    const QImage img = win.grab().toImage();
    QVERIFY(!img.isNull());

    // Scan one letter key only, so the legend's own contrast cannot mask a key problem.
    QWidget* keyWidget = nullptr;
    for (auto* w : win.findChildren<QWidget*>()) {
        const QVariant keyId = w->property("oskKeyId");
        if (keyId.isValid() && keyId.toString() == QLatin1String("a")) {
            keyWidget = w;
            break;
        }
    }
    QVERIFY2(keyWidget, "key 'a' not found");

    const qreal dpr = img.devicePixelRatio() > 0.0 ? img.devicePixelRatio() : 1.0;
    const QPoint origin = keyWidget->mapTo(&win, QPoint(0, 0));
    const QRect keyRect = QRect(qRound(origin.x() * dpr), qRound(origin.y() * dpr),
                                qRound(keyWidget->width() * dpr), qRound(keyWidget->height() * dpr))
                              .intersected(img.rect());
    QVERIFY2(keyRect.width() > 4 && keyRect.height() > 4, "key rect is degenerate");

    // The surface really comes from the palette.
    QVERIFY2(hasColor(img.copy(keyRect), black.rgb(), 2), "key surface is not the palette Button colour");

    qreal best = 0.0;
    QColor bestColor;
    for (int y = keyRect.top(); y <= keyRect.bottom(); ++y) {
        for (int x = keyRect.left(); x <= keyRect.right(); ++x) {
            const QColor pixel = img.pixelColor(x, y);
            const qreal ratio = contrastRatio(black, pixel);
            if (ratio > best) {
                best = ratio;
                bestColor = pixel;
            }
        }
    }
    QVERIFY2(best >= 4.5, qPrintable(QStringLiteral("best contrast on the key surface is %1:1 "
                                                    "(%2); the declared ButtonText was not overridden")
                                         .arg(best, 0, 'f', 2)
                                         .arg(bestColor.name())));
}

QTEST_MAIN(RenderingTest)
#include "test_rendering.moc"
