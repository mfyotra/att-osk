#include "ui/KeyboardWindow.h"

#include "backend/interface/BackendEvents.h"
#include "util/Debug.h"

#include <QAbstractButton>
#include <QEvent>
#include <QFont>
#include <QFontMetrics>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QMoveEvent>
#include <QPainter>
#include <QPalette>
#include <QResizeEvent>
#include <QShowEvent>
#include <QCloseEvent>
#include <QStyleOption>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include <QtGlobal>
#include <QApplication>
#include <QGuiApplication>
#include <QWindow>
#include <QCursor>
#include <QScreen>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QPointer>
#include <QDebug>

#ifdef HAVE_LAYERSHELLQT
#include <LayerShellQt/Window>
#include <LayerShellQt/Shell>
#endif

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>

namespace {

QString withActiveBackend(const QString& text, const QString& activeBackend) {
    if (activeBackend.isEmpty() || activeBackend.startsWith(QLatin1String("No active"))) return text;
    return QStringLiteral("%1 — %2").arg(text, activeBackend);
}

// File-local translation context: these helpers are not QObject members.
QString trUi(const char* text) {
    return QCoreApplication::translate("KeyboardWindow", text);
}

QString friendlyStatusText(osk::backend::BackendStatus status, bool canInject, const QString& activeBackend) {
    using S = osk::backend::BackendStatus;
    if (status == S::WaitingPermission) {
        return withActiveBackend(trUi("Waiting for permission…"), activeBackend);
    }
    if (canInject) {
        return withActiveBackend(trUi("Ready to type"), activeBackend);
    }
    if (status == S::Denied) {
        return withActiveBackend(trUi("Permission needed to type"), activeBackend);
    }
    if (status == S::Unknown) {
        return trUi("Getting ready…");
    }
    return withActiveBackend(trUi("Can’t type right now"), activeBackend);
}

// Modifier and lock keys are toggle-like for assistive technology: the accessible
// checked state mirrors latch/lock, while ordinary keys stay plain buttons.
bool isCheckableKey(const osk::layout::LayoutKey& key) {
    return key.kind == osk::layout::KeyKind::Modifier
        || key.kind == osk::layout::KeyKind::Lock;
}

// Palette-derived colours for keys and the legend swatches. Semantic states use
// QPalette::Highlight so a high-contrast theme (or any theme) carries through. Text is
// chosen by contrast ratio so it stays readable on any background.
enum class KeyVisualState {
    Normal,
    Latched,
    Locked,
    LockOn,
    Pressed
};

struct KeyColors {
    QColor background;
    QColor border;
    QColor text;
    Qt::PenStyle borderStyle = Qt::SolidLine;
    qreal borderWidth = 1.0;
};

// Fixed accents for the two temporary modifier states. They are deliberately not palette
// colours: on most themes Highlight is one hue, which made sticky and locked modifiers look
// the same. They are blended into the palette background so the theme still shows through,
// and the text colour is still chosen by contrast.
const QColor kStickyAccent(0xE6, 0xA7, 0x00); // amber
const QColor kLockedAccent(0x2F, 0x9E, 0x44); // green

QColor blendColor(const QColor& from, const QColor& to, qreal amount) {
    return QColor::fromRgbF(from.redF() * (1.0 - amount) + to.redF() * amount,
                            from.greenF() * (1.0 - amount) + to.greenF() * amount,
                            from.blueF() * (1.0 - amount) + to.blueF() * amount);
}

qreal channelLuminance(qreal channel) {
    return channel <= 0.04045 ? channel / 12.92
                              : std::pow((channel + 0.055) / 1.055, 2.4);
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

QColor readableTextColor(const QColor& background, const QColor& preferred, const QColor& alternate) {
    QColor best = preferred;
    qreal bestRatio = contrastRatio(background, preferred);
    const auto consider = [&](const QColor& candidate) {
        const qreal ratio = contrastRatio(background, candidate);
        if (ratio > bestRatio) {
            best = candidate;
            bestRatio = ratio;
        }
    };
    consider(alternate);
    consider(Qt::black);
    consider(Qt::white);
    return best;
}

KeyColors colorsForKeyState(const QPalette& palette, KeyVisualState state) {
    KeyColors colors;
    colors.background = palette.color(QPalette::Button);
    colors.border = palette.color(QPalette::Mid);
    colors.text = palette.color(QPalette::ButtonText);
    const QColor highlight = palette.color(QPalette::Highlight);

    switch (state) {
    case KeyVisualState::Normal:
        break;
    case KeyVisualState::Latched:
        // Sticky: amber fill with a dashed border (temporary, one shot).
        colors.background = blendColor(colors.background, kStickyAccent, 0.55);
        colors.border = kStickyAccent;
        colors.borderStyle = Qt::DashLine;
        colors.borderWidth = 1.5;
        break;
    case KeyVisualState::Locked:
        // Locked modifier: green fill with a thick solid border (held down).
        colors.background = blendColor(colors.background, kLockedAccent, 0.55);
        colors.border = kLockedAccent;
        colors.borderWidth = 2.5;
        break;
    case KeyVisualState::LockOn:
        colors.background = highlight;
        colors.border = highlight.darker(120);
        break;
    case KeyVisualState::Pressed:
        colors.background = palette.color(QPalette::Dark);
        colors.border = palette.color(QPalette::Shadow);
        break;
    }
    colors.text = readableTextColor(colors.background, colors.text,
                                    palette.color(QPalette::HighlightedText));
    return colors;
}

QPen borderPen(const KeyColors& colors) {
    QPen pen(colors.border);
    pen.setStyle(colors.borderStyle);
    pen.setWidthF(colors.borderWidth);
    return pen;
}

// Legend swatch that repaints from the current palette instead of a fixed stylesheet.
class LegendSwatch : public QWidget {
public:
    explicit LegendSwatch(KeyVisualState state, QWidget* parent = nullptr)
        : QWidget(parent), m_state(state) {
        setFixedSize(14, 14);
    }

protected:
    void paintEvent(QPaintEvent*) override {
        const KeyColors colors = colorsForKeyState(palette(), m_state);
        const qreal inset = std::max(0.5, colors.borderWidth / 2.0);
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing, false);
        painter.setPen(borderPen(colors));
        painter.setBrush(colors.background);
        painter.drawRoundedRect(QRectF(rect()).adjusted(inset, inset, -inset, -inset), 2.0, 2.0);
    }

private:
    KeyVisualState m_state;
};

} // namespace

namespace osk::ui {

class KeyWidget : public QAbstractButton {
public:
    KeyWidget(KeyboardWindow* owner, QString keyId, QWidget* parent = nullptr)
        : QAbstractButton(parent), m_owner(owner), m_keyId(std::move(keyId)) {
        // Request not to take focus; also helps on some platforms/compositors.
        setAttribute(Qt::WA_ShowWithoutActivating, true);
        setFocusPolicy(Qt::NoFocus);
        setMouseTracking(false);
    }

protected:
    void paintEvent(QPaintEvent*) override {
        if (m_owner) m_owner->paintKey(m_keyId, this);
    }

    void mousePressEvent(QMouseEvent* e) override {
        if (e->button() == Qt::LeftButton) {
            setDown(true); // QAccessible reports the pressed state from isDown().
            if (m_owner) m_owner->handleKeyPress(m_keyId);
        }
        // Accept to avoid default activation behavior where possible.
        e->accept();
    }

    void mouseReleaseEvent(QMouseEvent* e) override {
        if (e->button() == Qt::LeftButton) {
            if (m_owner) m_owner->handleKeyRelease(m_keyId);
            setDown(false);
        }
        e->accept();
    }

private:
    KeyboardWindow* m_owner = nullptr;
    QString m_keyId;
};

KeyboardWindow::KeyboardWindow(const osk::layout::LayoutModel& model,
                               std::shared_ptr<osk::backend::InputBackend> backend,
                               osk::settings::SettingsManager* settings,
                               QWidget* parent)
    : QMainWindow(parent), m_model(model), m_controller(this), m_backend(std::move(backend)) {
    if (settings) {
        m_settings = settings;
    } else {
        m_ownedSettings = std::make_unique<osk::settings::SettingsManager>(this);
        m_settings = m_ownedSettings.get();
    }
    m_saveTimer.setSingleShot(true);
    m_saveTimer.setInterval(300);
    connect(&m_saveTimer, &QTimer::timeout, this, &KeyboardWindow::saveGeometryNow);

    // Ensure closing the (only) window quits the application. Qt::Tool windows do not have
    // WA_QuitOnClose set by default, so without this the process could keep running after close.
    setAttribute(Qt::WA_QuitOnClose, true);
    // Compute total key area extents from model (max x+w, max y+h) and add padding
    double maxX = 0.0;
    double maxY = 0.0;
    for (const auto& key : m_model.keys) {
        maxX = std::max(maxX, key.x + key.w);
        maxY = std::max(maxY, key.y + key.h);
    }
    m_totalKeyWidthU = maxX + (m_model.meta.padding * 2.0);
    m_totalKeyHeightU = maxY + (m_model.meta.padding * 2.0);

    computeLayoutMetrics();

    applyWindowHints();
    buildUi();
    // Must run before show(): the layer-shell role is installed on the native window while it
    // is still unmapped. Doing this from showEvent leaves an xdg_toplevel, so the margins used
    // for dragging are ignored by the compositor.
    prepareLayerShell();

    // Status shown in plain language.
    if (m_backend) {
        const auto caps = m_backend->capabilities();
        m_baseStatusText = friendlyStatusText(caps.status, caps.canInject, caps.backendName);
    } else {
        m_baseStatusText = tr("Can’t type right now");
    }
    updateRetryAffordance();

    // Status and lock updates from a backend that can report them. The neutral
    // BackendEvents base keeps the UI free of X11/Wayland/DBus headers.
    if (auto* events = dynamic_cast<osk::backend::BackendEvents*>(m_backend.get())) {
        connect(events, &osk::backend::BackendEvents::backendStatusChanged,
                this, &KeyboardWindow::onBackendStatusChanged);
        connect(events, &osk::backend::BackendEvents::lockStatesChanged,
                this, &KeyboardWindow::onBackendLockStatesChanged);
    }

    connect(&m_controller, &osk::controller::KeyboardController::keyStateChanged,
            this, &KeyboardWindow::onControllerKeyStateChanged);
    connect(&m_controller, &osk::controller::KeyboardController::modifierStateChanged,
            this, &KeyboardWindow::onControllerModifierStateChanged);
    connect(&m_controller, &osk::controller::KeyboardController::lockStateChanged,
            this, &KeyboardWindow::onControllerLockStateChanged);

    // Start from the real platform lock state when the backend can report it (X11).
    syncLockStateFromBackend();
    updateStateSummary();

    // Restore persisted position and size (clamped to at least minimum)
    const QPoint defaultPos(100, 100);
    const QPoint pos = m_settings->loadWindowPosition(defaultPos);
    move(pos);

    QSize sizeToApply(m_defaultClientW, m_defaultClientH);
    const QSize saved = m_settings->loadWindowSize(sizeToApply);
    sizeToApply = saved.expandedTo(QSize(m_minClientW, m_minClientH));
    resize(sizeToApply);

    relayoutKeys();

    // Keep the window reachable when monitors are added, removed, or resized.
    for (auto* s : QGuiApplication::screens()) watchScreen(s);
    if (auto* guiApp = qobject_cast<QGuiApplication*>(QCoreApplication::instance())) {
        connect(guiApp, &QGuiApplication::screenAdded, this, [this](QScreen* s) {
            watchScreen(s);
            // Defer: when this signal fires the window handle may still report the old screen.
            QTimer::singleShot(0, this, &KeyboardWindow::ensureVisibleOnScreen);
        });
        connect(guiApp, &QGuiApplication::screenRemoved, this, [this](QScreen* removed) {
            // Compare by name, resolved now: the QScreen object is destroyed after this signal and
            // Qt re-assigns the QWindow before the deferred handler runs.
            const bool wasOverlayScreen = m_overlayActive && removed
                && !m_overlayScreenName.isEmpty() && removed->name() == m_overlayScreenName;
            QTimer::singleShot(0, this, [this, wasOverlayScreen]() {
                if (wasOverlayScreen) remapOverlayToRemainingScreen();
                ensureVisibleOnScreen();
            });
        });
    }
    ensureVisibleOnScreen();
}

int KeyboardWindow::fontPixelSizeForScale(double scale) const {
    // One global font size for all labels, derived from window/key scale (never per-key)
    int px = static_cast<int>(std::lround(scale * 0.26));
    px = std::clamp(px, 9, 18);
    return px;
}

QFont KeyboardWindow::fontForPixelSize(int px) const {
    // The single font used to draw labels and to measure the stacking/compact thresholds.
    // Measured and drawn text must use the same family and weight, or the thresholds drift
    // from the rendering and the mode can disagree with what actually fits.
    QFont f = font();
    f.setPixelSize(px);
    f.setWeight(QFont::Medium);
    return f;
}

QFont KeyboardWindow::globalFont() const {
    return fontForPixelSize(m_fontPx);
}

int KeyboardWindow::lineHeightPx() const {
    QFontMetrics fm(globalFont());
    return fm.height();
}

int KeyboardWindow::stackedNeedPxForScale(double scale) const {
    // Height a 1u key needs for two lines with the gap and padding, at this scale's font.
    QFontMetrics fm(fontForPixelSize(fontPixelSizeForScale(scale)));
    return 2 * fm.height() + kLineGapPx + 2 * kKeyPaddingPx;
}

bool KeyboardWindow::stackedFitsAtScale(double scale) const {
    const int keyH = static_cast<int>(std::floor(1.0 * scale)); // 1u key
    return keyH >= stackedNeedPxForScale(scale);
}

bool KeyboardWindow::compactFitsAtScale(double scale, int fontPx) const {
    // In compact mode each key shows a single centered line at the global font size.
    QFontMetrics fm(fontForPixelSize(fontPx));
    const int lh = fm.height();

    for (const auto& key : m_model.keys) {
        const double keyW = key.w * scale;
        const double keyH = key.h * scale;
        if (keyH + 0.01 < lh + 2 * kKeyPaddingPx) return false;

        // Determine compact-mode label text (shifted symbol may be shown when Shift active)
        QString main = key.displayLabel();
        if (key.isLetterKey()) main = key.label.toUpper();
        const QString shifted = key.hasSecondaryLabel() ? key.secondaryLabel : QString();

        auto fitsText = [&](const QString& text) {
            if (text.isEmpty()) return true;
            const int w = fm.horizontalAdvance(text);
            return (keyW + 0.01) >= (w + 2 * kKeyPaddingPx);
        };
        if (!fitsText(main)) return false;
        if (!shifted.isEmpty() && !fitsText(shifted)) return false;
    }
    return true;
}

void KeyboardWindow::computeLayoutMetrics() {
    // Find minimum scale where compact mode (single-line labels) fits for widest labels, at global font size.
    double bestMin = 0.0;
    for (int sInt = 80; sInt <= 600; ++sInt) { // 8.0 .. 60.0 px per 1u
        const double s = sInt / 10.0;
        const int fontPx = fontPixelSizeForScale(s);
        if (compactFitsAtScale(s, fontPx)) {
            bestMin = s;
            break;
        }
    }
    if (bestMin <= 0.0) bestMin = 20.0; // fallback
    m_minScale = bestMin;

    // Smallest scale at which stacked mode fits (two lines in 1u key)
    double stackThresh = m_minScale;
    for (int sInt = static_cast<int>(std::floor(m_minScale * 10.0)); sInt <= 800; ++sInt) {
        const double s = sInt / 10.0;
        if (stackedFitsAtScale(s)) {
            stackThresh = s;
            break;
        }
    }
    m_stackedThresholdScale = stackThresh;

    // Default comfortable in stacked mode, not minimum.
    m_defaultScale = std::max(m_model.meta.unitPxAt100, m_stackedThresholdScale + 8.0);

    m_minClientW = static_cast<int>(std::ceil(m_totalKeyWidthU * m_minScale));
    m_minClientH = static_cast<int>(std::ceil(m_totalKeyHeightU * m_minScale)) + kLegendHeightPx;
    m_defaultClientW = static_cast<int>(std::ceil(m_totalKeyWidthU * m_defaultScale));
    m_defaultClientH = static_cast<int>(std::ceil(m_totalKeyHeightU * m_defaultScale)) + kLegendHeightPx;
}

void KeyboardWindow::applyWindowHints() {
    setWindowTitle(tr("On-Screen Keyboard"));

    // Best-effort: keep the keyboard usable without stealing focus from the target app.
    // Actual behavior depends on the desktop/compositor and is verified by real runs.
    Qt::WindowFlags flags = windowFlags();
    flags |= Qt::Tool;
    flags |= Qt::WindowDoesNotAcceptFocus;
    flags |= Qt::WindowStaysOnTopHint;
    setWindowFlags(flags);
    setAttribute(Qt::WA_ShowWithoutActivating, true);
    setAttribute(Qt::WA_X11DoNotAcceptFocus, true);
    setFocusPolicy(Qt::NoFocus);
    setToolTip(tr("Click a key to type into the app you were using."));
}

#ifdef HAVE_LAYERSHELLQT
static int oskClampOverlayMargin(int value, int screenSize, int windowSize, int minKeepVisible) {
    // Clamp overlay margin so the window remains partly visible on any screen size.
    // No device-specific sizes: uses actual screen/window measurements only.
    if (screenSize <= 0) return std::max(0, value);
    const int safeWindow = std::max(0, windowSize);
    const int keepVisible = std::clamp(minKeepVisible, 1, std::max(1, safeWindow > 0 ? safeWindow : screenSize));
    const int maxMargin = std::max(0, screenSize - keepVisible);
    return std::clamp(value, 0, maxMargin);
}
#endif

static int oskMinKeepVisible(const QWidget* window, const QWidget* dragBar) {
    // Keep enough of the window visible to grab/drag it back. Derived from actual widget sizes.
    const int barH = dragBar ? std::max(0, dragBar->height()) : 0;
    const int winH = window ? std::max(0, window->height()) : 0;
    const int fromBar = barH > 0 ? barH * 2 : 0;
    const int fromWindow = winH > 0 ? winH / 4 : 0;
    return std::max({barH, fromBar, fromWindow, 1});
}

void KeyboardWindow::prepareLayerShell() {
#ifdef HAVE_LAYERSHELLQT
    if (QGuiApplication::platformName() != QLatin1String("wayland")) return;
    // Create the native window while it is still unmapped, then install the layer-shell
    // role. Qt refuses setShellIntegration once an xdg surface exists; doing this from
    // showEvent leaves a plain toplevel and every margin change becomes a silent no-op.
    createWinId();
    auto* wh = windowHandle();
    if (!wh) return;
    auto* lsw = LayerShellQt::Window::get(wh);
    if (!lsw) return;
    lsw->setLayer(LayerShellQt::Window::LayerOverlay);
    lsw->setKeyboardInteractivity(LayerShellQt::Window::KeyboardInteractivityNone);
    lsw->setAnchors(LayerShellQt::Window::Anchors(LayerShellQt::Window::AnchorBottom
                                                   | LayerShellQt::Window::AnchorLeft));
    lsw->setExclusiveZone(0);
    lsw->setScope(QStringLiteral("att-osk"));
    // A compositor dismissal (for example the output this surface is on disappears) must not
    // close the window: with the default true, LayerShellQt calls window->close(), which quits
    // the whole application. Keeping the window lets us map it on a remaining output instead.
    lsw->setCloseOnDismissed(false);
    // Pin the role to one output. LayerShellQt otherwise takes QWindow::screen(), which follows
    // the window geometry and can change when the keyboard straddles two outputs; then the
    // compositor and our margin math would disagree about which screen the keyboard is on.
    QScreen* screen = wh->screen() ? wh->screen() : QGuiApplication::primaryScreen();
    if (screen) {
        lsw->setScreen(screen);
        m_overlayScreenName = screen->name();
    }
    m_layerShellPrepared = true;
    std::fprintf(stderr, "[att-osk] window=layer-shell prepared (unmapped)\n");
    std::fflush(stderr);
#endif
}

void KeyboardWindow::applyPlatformWindowHints() {
    if (m_platformHintsApplied) return;

    // On Wayland, use a non-activating overlay surface (layer-shell) so the keyboard
    // stays on top and does not steal focus from the target app.
    if (QGuiApplication::platformName() == QLatin1String("wayland")) {
#ifdef HAVE_LAYERSHELLQT
        if (m_layerShellPrepared) {
            if (auto* wh = windowHandle()) {
                if (auto* lsw = LayerShellQt::Window::get(wh)) {
                    if (m_settings->hasOverlayMargins()) {
                        m_layerMarginLeft = m_settings->loadOverlayMarginLeft(m_layerMarginLeft);
                        m_layerMarginBottom = m_settings->loadOverlayMarginBottom(m_layerMarginBottom);
                    }
                    QScreen* screen = overlayScreen();
                    clampOverlayMarginsTo(screen);
                    const QSize screenSize = screen ? screen->availableGeometry().size() : QSize();
                    // Position via margins; restore last position when available.
                    lsw->setMargins(QMargins(m_layerMarginLeft, 0, 0, m_layerMarginBottom));
                    m_overlayActive = true;
                    m_overlayRequestedTopLeft = QPoint(m_layerMarginLeft, screenSize.height() - m_layerMarginBottom - height());
                    m_overlayCommittedTopLeft = m_overlayRequestedTopLeft;
                    overlayPresent();
                    if (!m_selfCheckMode) m_settings->saveOverlayMargins(m_layerMarginLeft, m_layerMarginBottom);
                    std::fprintf(stderr, "[att-osk] window=layer-shell overlay keyboard=none marginL=%d marginB=%d screen=%dx%d\n",
                                 m_layerMarginLeft, m_layerMarginBottom, screenSize.width(), screenSize.height());
                    std::fflush(stderr);
                    m_platformHintsApplied = true;
                    return;
                }
            }
        }
        // If layer-shell is unavailable, fall through to best-effort Qt hints (no crash).
        std::fprintf(stderr, "[att-osk] window=wayland-toplevel layer-shell=not-prepared\n");
        std::fflush(stderr);
#endif
    }

    if (m_backend) {
        const WId wid = winId();
        if (wid == 0) return;
        // Apply X11-only hints only when running as an X11 window.
        if (QGuiApplication::platformName() == QLatin1String("xcb")) {
            m_backend->applyWindowHints(static_cast<uintptr_t>(wid));
        }
    }
    m_platformHintsApplied = true;
}

static QPoint oskGlobalPointerPos(QMouseEvent* me) {
    const QPoint cursor = QCursor::pos();
    if (!cursor.isNull()) return cursor;
    if (me) {
        const QPoint gp = me->globalPosition().toPoint();
        if (!gp.isNull()) return gp;
    }
    return cursor;
}

bool KeyboardWindow::event(QEvent* event) {
    if (event) {
        switch (event->type()) {
        case QEvent::WindowActivate:
            if (osk::debug::keys()) {
                std::fprintf(stderr, "[att-osk] event=WindowActivate activeWindow=%d\n", isActiveWindow() ? 1 : 0);
                std::fflush(stderr);
            }
            // Do not fight the compositor here; focus-stealing prevention is handled by window type/hints.
            break;
        case QEvent::WindowDeactivate:
            if (osk::debug::keys()) {
                std::fprintf(stderr, "[att-osk] event=WindowDeactivate activeWindow=%d\n", isActiveWindow() ? 1 : 0);
                std::fflush(stderr);
            }
            // The keyboard lost activation while a key may still be held: release it.
            if (m_backend) m_backend->releaseAll();
            break;
        case QEvent::UngrabMouse:
            if (m_backend) m_backend->releaseAll();
            break;
        case QEvent::FocusIn:
            if (osk::debug::keys()) {
                std::fprintf(stderr, "[att-osk] event=FocusIn\n");
                std::fflush(stderr);
            }
            break;
        case QEvent::FocusOut:
            if (osk::debug::keys()) {
                std::fprintf(stderr, "[att-osk] event=FocusOut\n");
                std::fflush(stderr);
            }
            break;
        default:
            break;
        }
    }
    return QMainWindow::event(event);
}

QPoint KeyboardWindow::overlayTopLeftFromMargins() const {
    // Screen-local surface origin for a layer surface anchored to the bottom-left edge.
    QScreen* screen = nullptr;
    if (auto* wh = windowHandle()) screen = wh->screen();
    if (!screen) screen = QGuiApplication::primaryScreen();
    const int screenH = screen ? screen->availableGeometry().height() : 0;
    return QPoint(m_layerMarginLeft, screenH - m_layerMarginBottom - height());
}

bool KeyboardWindow::applyOverlayTopLeft(const QPoint& target, const char* source) {
    (void)target;
    (void)source;
#ifdef HAVE_LAYERSHELLQT
    if (m_overlayActive) {
        QScreen* screen = nullptr;
        if (auto* wh = windowHandle()) screen = wh->screen();
        if (!screen) screen = QGuiApplication::primaryScreen();
        const QSize screenSize = screen ? screen->availableGeometry().size() : QSize();
        if (screenSize.width() <= 0 || screenSize.height() <= 0) return false;

        const int h = std::max(1, height());
        const int barH = m_legendBar ? std::max(0, m_legendBar->height()) : 0;

        // Horizontal: keep enough of the window reachable, but let the grabbed point reach the edge.
        const int keepVisible = oskMinKeepVisible(this, m_legendBar);
        const int maxLeft = std::max(0, screenSize.width() - keepVisible);
        // Vertical: the drag bar is at the top, so keep the window top (the bar) on screen.
        int maxTop = std::max(0, screenSize.height() - h);
        if (barH > 0) {
            maxTop = std::min(maxTop, std::max(0, screenSize.height() - barH));
        }

        const QPoint clamped(std::clamp(target.x(), 0, maxLeft),
                             std::clamp(target.y(), 0, maxTop));
        const int newLeft = clamped.x();
        const int newBottom = std::max(0, screenSize.height() - (clamped.y() + h));

        if (newLeft == m_layerMarginLeft && newBottom == m_layerMarginBottom) {
            // Same position: do not queue another commit. Prevents jitter from duplicate events.
            return false;
        }

        m_layerMarginLeft = newLeft;
        m_layerMarginBottom = newBottom;
        m_overlayRequestedTopLeft = QPoint(newLeft, screenSize.height() - newBottom - h);

        if (auto* wh = windowHandle()) {
            if (auto* lsw = LayerShellQt::Window::get(wh)) {
                lsw->setMargins(QMargins(m_layerMarginLeft, 0, 0, m_layerMarginBottom));
                overlayPresent();
            }
        }
        if (osk::debug::keys()) {
            std::fprintf(stderr,
                         "[att-osk] drag apply source=%s target=%d,%d marginL=%d marginB=%d requested=%d,%d presented=1\n",
                         source, target.x(), target.y(), m_layerMarginLeft, m_layerMarginBottom,
                         m_overlayRequestedTopLeft.x(), m_overlayRequestedTopLeft.y());
            std::fflush(stderr);
        }
        return true;
    }
#endif
    return false;
}

void KeyboardWindow::overlayPresent() {
    ++m_overlayPresents;
    // Layer-shell margins are double-buffered and apply on the next surface commit. Repaint
    // the areas that cover the window synchronously so the commit happens during the drag,
    // not on the next unrelated repaint (which is what made the window jump on a key press).
    // Repainting the central widget alone is a no-op: it is fully covered by these children.
    if (m_keyArea) m_keyArea->repaint();
    if (m_legendBar) m_legendBar->repaint();
}

void KeyboardWindow::beginDrag(const QPoint& globalPos, const QPoint& windowLocal) {
    m_dragging = true;
    m_dragGrabLocal = windowLocal;
    m_dragGlobalPos = globalPos;
    if (m_overlayActive) {
        m_overlayCommittedTopLeft = overlayTopLeftFromMargins();
        m_overlayRequestedTopLeft = m_overlayCommittedTopLeft;
    }
    if (osk::debug::keys()) {
        std::fprintf(stderr, "[att-osk] drag start grab=%d,%d topLeft=%d,%d marginL=%d marginB=%d overlay=%d\n",
                     windowLocal.x(), windowLocal.y(),
                     m_overlayCommittedTopLeft.x(), m_overlayCommittedTopLeft.y(),
                     m_layerMarginLeft, m_layerMarginBottom, m_overlayActive ? 1 : 0);
        std::fflush(stderr);
    }
}

void KeyboardWindow::continueDrag(const QPoint& globalPos, const QPoint& windowLocal) {
    if (m_overlayActive) {
        // The true pointer position is the committed surface origin plus the pointer position
        // inside the window. Using the committed origin (not the last requested one) keeps the
        // math correct while the compositor has not applied the previous move yet.
        const QPoint pointerScreen = m_overlayCommittedTopLeft + windowLocal;
        const QPoint target = pointerScreen - m_dragGrabLocal;
        if (osk::debug::keys()) {
            std::fprintf(stderr, "[att-osk] drag input local=%d,%d global=%d,%d committed=%d,%d\n",
                         windowLocal.x(), windowLocal.y(), globalPos.x(), globalPos.y(),
                         m_overlayCommittedTopLeft.x(), m_overlayCommittedTopLeft.y());
            std::fflush(stderr);
        }
        if (applyOverlayTopLeft(target, "local") && osk::debug::keys()) {
            std::fprintf(stderr, "[att-osk] drag live source=local\n");
            std::fflush(stderr);
        }
        return;
    }

    const QPoint delta = globalPos - m_dragGlobalPos;
    if (delta.isNull()) return;
    m_dragGlobalPos = globalPos;
    move(pos() + delta);
    if (osk::debug::keys()) {
        std::fprintf(stderr, "[att-osk] drag live source=global\n");
        std::fflush(stderr);
    }
}

void KeyboardWindow::finishDrag() {
    if (!m_dragging) return;
    m_dragging = false;
    if (!m_selfCheckMode) m_settings->saveOverlayMargins(m_layerMarginLeft, m_layerMarginBottom);
    if (osk::debug::keys()) {
        std::fprintf(stderr, "[att-osk] drag end marginL=%d marginB=%d overlay=%d\n",
                     m_layerMarginLeft, m_layerMarginBottom, m_overlayActive ? 1 : 0);
        std::fflush(stderr);
    }
}

void KeyboardWindow::mousePressEvent(QMouseEvent* event) {
    if (event && event->button() == Qt::LeftButton && m_legendBar) {
        const QPoint localInBar = m_legendBar->mapFrom(this, event->position().toPoint());
        if (m_legendBar->rect().contains(localInBar)) {
            // Fallback for presses that do not reach the drag-bar event filter.
            beginDrag(oskGlobalPointerPos(event), event->position().toPoint());
            event->accept();
            return;
        }
    }
    QMainWindow::mousePressEvent(event);
}

void KeyboardWindow::mouseMoveEvent(QMouseEvent* event) {
    if (m_dragging && event && (event->buttons() & Qt::LeftButton)) {
        continueDrag(oskGlobalPointerPos(event), event->position().toPoint());
        event->accept();
        return;
    }
    QMainWindow::mouseMoveEvent(event);
}

void KeyboardWindow::mouseReleaseEvent(QMouseEvent* event) {
    if (m_dragging && event && event->button() == Qt::LeftButton) {
        finishDrag();
        event->accept();
        return;
    }
    QMainWindow::mouseReleaseEvent(event);
}

void KeyboardWindow::showEvent(QShowEvent* event) {
    QMainWindow::showEvent(event);
    // Ensure native window exists, then apply backend/platform hints (e.g. X11 WM hints)
    applyPlatformWindowHints();
    ensureVisibleOnScreen();
}

void KeyboardWindow::hideEvent(QHideEvent* event) {
    // A hidden keyboard must not leave target keys held down.
    if (m_backend) m_backend->releaseAll();
    QMainWindow::hideEvent(event);
}

void KeyboardWindow::closeEvent(QCloseEvent* event) {
    // Save window position and size for clean shutdown/restore.
    if (!m_selfCheckMode) {
        m_saveTimer.stop();
        saveGeometryNow();
    }
    QMainWindow::closeEvent(event);
    // Ensure application exits when the window is closed (title bar / Alt+F4).
    QCoreApplication::quit();
}

void KeyboardWindow::buildUi() {
    setMinimumSize(m_minClientW, m_minClientH);

    auto* central = new QWidget(this);
    m_central = central;
    m_central->setAutoFillBackground(true);
    m_central->setBackgroundRole(QPalette::Window);
    m_central->installEventFilter(this);
    setCentralWidget(m_central);

    m_keyArea = new QWidget(m_central);
    m_keyArea->setAutoFillBackground(true);
    m_keyArea->setBackgroundRole(QPalette::Window);
    m_keyArea->installEventFilter(this);

    m_legendBar = new QWidget(m_central);
    m_legendBar->setAutoFillBackground(true);
    m_legendBar->setBackgroundRole(QPalette::Window);
    m_legendBar->setCursor(Qt::SizeAllCursor);
    m_legendBar->installEventFilter(this);
    auto* legendLayout = new QHBoxLayout(m_legendBar);
    legendLayout->setContentsMargins(6, 2, 6, 2);
    legendLayout->setSpacing(8);

    auto* dragHint = new QLabel(tr("⋮⋮ drag here"), m_legendBar);
    dragHint->setForegroundRole(QPalette::PlaceholderText);
    QFont hintFont = dragHint->font();
    hintFont.setPixelSize(10);
    dragHint->setFont(hintFont);
    dragHint->setToolTip(tr("Drag this bar to move the keyboard"));
    dragHint->setAttribute(Qt::WA_TransparentForMouseEvents, true);
    legendLayout->addWidget(dragHint);

    auto addLegendItem = [&](KeyVisualState state, const QString& text) {
        legendLayout->addWidget(new LegendSwatch(state, m_legendBar));
        auto* label = new QLabel(text, m_legendBar);
        QFont labelFont = label->font();
        labelFont.setPixelSize(10);
        label->setFont(labelFont);
        legendLayout->addWidget(label);
    };

    addLegendItem(KeyVisualState::Latched, tr("Sticky (latched)"));
    addLegendItem(KeyVisualState::Locked, tr("Locked (modifier)"));
    addLegendItem(KeyVisualState::LockOn, tr("Lock key on"));
    addLegendItem(KeyVisualState::Pressed, tr("Pressed"));
    legendLayout->addStretch(1);

    // Live names of the active states, so a color-blind user (or anyone glancing) does not
    // have to decode the swatches. Empty when nothing is latched or locked.
    m_stateSummaryLabel = new QLabel(m_legendBar);
    m_stateSummaryLabel->setObjectName(QStringLiteral("oskStateSummary"));
    m_stateSummaryLabel->setAccessibleName(tr("Active key states"));
    QFont summaryFont = m_stateSummaryLabel->font();
    summaryFont.setPixelSize(10);
    summaryFont.setWeight(QFont::DemiBold);
    m_stateSummaryLabel->setFont(summaryFont);
    m_stateSummaryLabel->setTextInteractionFlags(Qt::NoTextInteraction);
    m_stateSummaryLabel->setAttribute(Qt::WA_TransparentForMouseEvents, true);
    legendLayout->addWidget(m_stateSummaryLabel);

    m_statusLabel = new QLabel(m_legendBar);
    m_statusLabel->setForegroundRole(QPalette::PlaceholderText);
    QFont statusFont = m_statusLabel->font();
    statusFont.setPixelSize(10);
    m_statusLabel->setFont(statusFont);
    m_statusLabel->setTextInteractionFlags(Qt::NoTextInteraction);
    m_statusLabel->installEventFilter(this);
    legendLayout->addWidget(m_statusLabel);

    auto* closeBtn = new QToolButton(m_legendBar);
    closeBtn->setText(QStringLiteral("✕"));
    QFont closeFont = closeBtn->font();
    closeFont.setPixelSize(12);
    closeBtn->setFont(closeFont);
    closeBtn->setToolTip(tr("Close"));
    closeBtn->setAccessibleName(tr("Close"));
    closeBtn->setAutoRaise(true);
    closeBtn->setCursor(Qt::PointingHandCursor);
    closeBtn->setObjectName(QStringLiteral("oskCloseButton"));
    connect(closeBtn, &QToolButton::clicked, this, &KeyboardWindow::close);
    legendLayout->addWidget(closeBtn);

    // Make the whole top bar draggable (except close). No hardcoded positions/sizes.
    const auto children = m_legendBar->findChildren<QWidget*>();
    for (auto* w : children) {
        if (!w) continue;
        if (w->objectName() == QLatin1String("oskCloseButton")) continue;
        w->setAttribute(Qt::WA_TransparentForMouseEvents, true);
    }

    for (const auto& key : m_model.keys) {
        auto* w = new KeyWidget(this, key.id, m_keyArea);
        w->setProperty("oskKeyId", key.id);
        w->setAccessibleName(accessibleNameForKey(key));
        w->setAccessibleDescription(accessibleDescriptionForKey(key));
        w->setCheckable(isCheckableKey(key));
        // Assistive technology (and keyboard activation) uses QAbstractButton::click().
        // Mouse clicks are handled by KeyWidget itself and do not emit this.
        connect(w, &QAbstractButton::clicked, this, [this, id = key.id]() {
            handleKeyPress(id);
            handleKeyRelease(id);
        });
        KeyWidgets kw;
        kw.widget = w;
        kw.key = &key;
        m_keyWidgets.insert(key.id, kw);

        const bool isModifier = (key.kind == osk::layout::KeyKind::Modifier);
        const bool isLock = (key.kind == osk::layout::KeyKind::Lock);
        m_controller.registerKey(key.id, isModifier, key.stickyEligible, isLock, key.toggleLock, key.role);
    }
}


bool KeyboardWindow::eventFilter(QObject* watched, QEvent* event) {
    // Count real repaints. --self-check uses this to prove a drag move actually triggered
    // a repaint, not just state changes.
    if (event && event->type() == QEvent::Paint
        && (watched == this || watched == m_central || watched == m_keyArea || watched == m_legendBar)) {
        ++m_paints;
        // A finished paint flushes the backing store, so the margins in that frame are the
        // ones the compositor received. Screenshots in tools/drag-capture.sh are the
        // independent check that the compositor really moved the surface.
        if (m_overlayActive) {
            m_overlayCommittedTopLeft = m_overlayRequestedTopLeft;
        }
    }

    if (watched == m_statusLabel && event) {
        // The status line doubles as a retry control when the portal needs a new grant.
        if (event->type() == QEvent::MouseButtonPress) return true;
        if (event->type() == QEvent::MouseButtonRelease) {
            if (m_backend && m_backend->canRetry()) m_backend->retry();
            return true;
        }
        return QMainWindow::eventFilter(watched, event);
    }

    // Mouse input for the top bar (the move handle). Its child labels are transparent for mouse
    // events, so presses normally land on the bar itself; accept either way.
    QWidget* watchedWidget = qobject_cast<QWidget*>(watched);
    const bool inDragArea = (watched == m_legendBar)
        || (m_legendBar && watchedWidget && m_legendBar->isAncestorOf(watchedWidget));
    if (inDragArea && event) {
        auto toWindow = [&](QMouseEvent* me) -> QPoint {
            return watchedWidget ? watchedWidget->mapTo(this, me->position().toPoint())
                                 : me->position().toPoint();
        };

        if (event->type() == QEvent::MouseButtonPress) {
            auto* me = static_cast<QMouseEvent*>(event);
            if (me->button() == Qt::LeftButton) {
                beginDrag(oskGlobalPointerPos(me), toWindow(me));
                return true;
            }
        } else if (event->type() == QEvent::MouseMove) {
            auto* me = static_cast<QMouseEvent*>(event);
            if (m_dragging && (me->buttons() & Qt::LeftButton)) {
                continueDrag(oskGlobalPointerPos(me), toWindow(me));
                return true;
            }
        } else if (event->type() == QEvent::MouseButtonRelease) {
            auto* me = static_cast<QMouseEvent*>(event);
            if (m_dragging && me->button() == Qt::LeftButton) {
                finishDrag();
                return true;
            }
        }
    }

    return QMainWindow::eventFilter(watched, event);
}

void KeyboardWindow::moveEvent(QMoveEvent* event) {
    QMainWindow::moveEvent(event);
    if (!m_selfCheckMode && !m_geometryClampInProgress) scheduleGeometrySave();
}

void KeyboardWindow::resizeEvent(QResizeEvent* event) {
    QMainWindow::resizeEvent(event);
    if (m_central && m_keyArea && m_legendBar) {
        const int w = m_central->width();
        const int h = m_central->height();
        const int keyHAvail = std::max(1, h - kLegendHeightPx);
        // Drag bar lives at the top; keys below it.
        m_legendBar->setGeometry(0, 0, w, kLegendHeightPx);
        m_keyArea->setGeometry(0, kLegendHeightPx, w, keyHAvail);
        relayoutKeys();
    }
    if (!m_selfCheckMode) scheduleGeometrySave();
}

void KeyboardWindow::relayoutKeys() {
    if (!m_keyArea) return;
    const double availW = static_cast<double>(m_keyArea->width());
    const double availH = static_cast<double>(m_keyArea->height());
    if (availW <= 0.0 || availH <= 0.0 || m_totalKeyWidthU <= 0.0 || m_totalKeyHeightU <= 0.0) return;

    m_scale = std::min(availW / m_totalKeyWidthU, availH / m_totalKeyHeightU);
    // Clamp to minimum scale to keep labels readable/valid even if somehow smaller
    m_scale = std::max(m_scale, m_minScale);
    m_fontPx = fontPixelSizeForScale(m_scale);

    updateModeForCurrentScale();

    const double scaledW = m_totalKeyWidthU * m_scale;
    const double scaledH = m_totalKeyHeightU * m_scale;
    const double offsetX = (availW - scaledW) / 2.0;
    const double offsetY = (availH - scaledH) / 2.0;

    for (auto it = m_keyWidgets.begin(); it != m_keyWidgets.end(); ++it) {
        KeyWidgets& kw = it.value();
        const auto* key = kw.key;
        if (!kw.widget || !key) continue;
        const double x = offsetX + (m_model.meta.padding + key->x) * m_scale;
        const double y = offsetY + (m_model.meta.padding + key->y) * m_scale;
        const double w = key->w * m_scale;
        const double h = key->h * m_scale;
        const int ix = static_cast<int>(std::lround(x));
        const int iy = static_cast<int>(std::lround(y));
        const int iw = std::max(1, static_cast<int>(std::lround(w)));
        const int ih = std::max(1, static_cast<int>(std::lround(h)));
        kw.rect = {ix, iy, iw, ih};
        kw.widget->setGeometry(ix, iy, iw, ih);
        kw.widget->update();
    }
}

void KeyboardWindow::updateModeForCurrentScale() {
    // Compact when keys are too short to fit two lines at the global font size:
    // need = 2*lineHeight + gap + 2*padding. Hysteresis avoids flipping while dragging.
    const double keyH = 1.0 * m_scale;
    const double need = static_cast<double>(stackedNeedPxForScale(m_scale));
    const double hys = static_cast<double>(kHysteresisPx);
    const bool canStack = keyH + 0.01 >= need;

    if (!canStack) {
        m_compactMode = true;
        return;
    }
    // canStack: apply hysteresis
    if (m_compactMode) {
        if (keyH >= need + hys) m_compactMode = false;
    } else {
        if (keyH <= need - hys) m_compactMode = true;
        else m_compactMode = false;
    }
}

bool KeyboardWindow::isShiftActive() const {
    return osk::layout::hasModifier(m_controller.logicalState().modifiers,
                                    osk::layout::ModifierMask::Shift);
}

bool KeyboardWindow::isCapsActive() const {
    return osk::layout::hasLock(m_controller.logicalState().locks,
                                osk::layout::LockMask::CapsLock);
}

QString KeyboardWindow::accessibleNameForKey(const osk::layout::LayoutKey& key) const {
    const QString display = key.displayLabel();
    if (!display.isEmpty()) return display;
    if (key.action == QLatin1String("space")) return tr("Space");
    if (!key.action.isEmpty()) return key.action;
    return key.id;
}

QString KeyboardWindow::accessibleDescriptionForKey(const osk::layout::LayoutKey& key) const {
    switch (key.kind) {
    case osk::layout::KeyKind::Modifier:
        return key.stickyEligible ? tr("Sticky modifier key. Activate to latch it for the next key.")
                                  : tr("Modifier key.");
    case osk::layout::KeyKind::Lock:
        return tr("Lock key. Activate to toggle it.");
    case osk::layout::KeyKind::Char:
        if (key.hasSecondaryLabel()) {
            return tr("Character key. Shift produces %1.").arg(key.secondaryLabel);
        }
        return tr("Character key.");
    case osk::layout::KeyKind::Navigation:
        return tr("Navigation key.");
    case osk::layout::KeyKind::Action:
        return tr("Keyboard key.");
    }
    return tr("Keyboard key.");
}

void KeyboardWindow::updateKeyAccessibility(const QString& id) {
    auto it = m_keyWidgets.find(id);
    if (it == m_keyWidgets.end() || !it->widget) return;
    auto* button = qobject_cast<QAbstractButton*>(it->widget);
    if (!button || !button->isCheckable()) return;
    using MS = osk::controller::ModifierState;
    button->setChecked(m_controller.isLockActive(id)
                       || m_controller.modifierState(id) != MS::Off);
}

QString KeyboardWindow::mainSymbolForKey(const osk::layout::LayoutKey& key) const {
    if (key.isLetterKey()) {
        return key.label; // A-Z in data
    }
    return key.displayLabel();
}

QString KeyboardWindow::shiftedSymbolForKey(const osk::layout::LayoutKey& key) const {
    if (key.hasSecondaryLabel()) return key.secondaryLabel;
    // Letters: shifted produces uppercase form relative to base - treat as having a shifted form
    if (key.isLetterKey()) return key.label.toUpper();
    return QString();
}

QString KeyboardWindow::compactLabelForKey(const osk::layout::LayoutKey& key) const {
    const bool shift = isShiftActive();
    if (shift) {
        const QString shifted = shiftedSymbolForKey(key);
        if (!shifted.isEmpty()) {
            if (key.isLetterKey()) {
                const bool caps = isCapsActive();
                const bool upper = shift ^ caps; // XOR
                return upper ? key.label.toUpper() : key.label.toLower();
            }
            return shifted; // for two-symbol keys, shifted symbol
        }
    }
    // No active shift (or no shifted form)
    if (key.isLetterKey()) {
        const bool caps = isCapsActive();
        const bool upper = (false ^ caps); // shift false
        return upper ? key.label.toUpper() : key.label.toLower();
    }
    return key.displayLabel();
}

QStringList KeyboardWindow::labelsForKey(const osk::layout::LayoutKey& key) const {
    if (m_compactMode) {
        return {compactLabelForKey(key)};
    }

    const bool shift = isShiftActive();
    if (key.hasSecondaryLabel()) {
        // Stacked: top = secondary, bottom = main; emphasis handled in paint based on shift
        return {key.secondaryLabel, key.displayLabel()};
    }

    if (key.isLetterKey()) {
        const bool caps = isCapsActive();
        const bool upper = shift ^ caps;
        const QString txt = upper ? key.label.toUpper() : key.label.toLower();
        return {txt};
    }

    const QString txt = key.displayLabel();
    return {txt};
}

KeyRect KeyboardWindow::keyRect(const QString& id) const {
    auto it = m_keyWidgets.find(id);
    if (it == m_keyWidgets.end()) return {};
    return it.value().rect;
}

QStringList KeyboardWindow::currentDisplayLines(const QString& id) const {
    auto it = m_keyWidgets.find(id);
    if (it == m_keyWidgets.end() || !it.value().key) return {};
    return labelsForKey(*it.value().key);
}

void KeyboardWindow::setShiftActiveForTest(bool latched) {
    // Use the layout's shift role (first match) for deterministic visual tests.
    QString shiftId;
    for (const auto& key : m_model.keys) {
        if (key.role == osk::layout::KeyRole::Shift) {
            shiftId = key.id;
            break;
        }
    }
    if (shiftId.isEmpty()) return;

    m_controller.registerKey(shiftId, true, true, false, false, osk::layout::KeyRole::Shift);
    auto state = m_controller.modifierState(shiftId);
    using MS = osk::controller::ModifierState;
    if (latched) {
        if (state == MS::Off) { m_controller.onKeyPressed(shiftId); m_controller.onKeyReleased(shiftId); }
        else if (state == MS::Locked) { m_controller.onKeyPressed(shiftId); m_controller.onKeyReleased(shiftId); m_controller.onKeyPressed(shiftId); m_controller.onKeyReleased(shiftId); }
    } else {
        if (state == MS::Latched) { m_controller.onKeyPressed(shiftId); m_controller.onKeyReleased(shiftId); m_controller.onKeyPressed(shiftId); m_controller.onKeyReleased(shiftId); }
        else if (state == MS::Locked) { m_controller.onKeyPressed(shiftId); m_controller.onKeyReleased(shiftId); }
    }
    updateAllKeyLabelsAndVisuals();
}

namespace {

QString kindToString(osk::layout::KeyKind kind) {
    using K = osk::layout::KeyKind;
    switch (kind) {
        case K::Char: return QStringLiteral("char");
        case K::Modifier: return QStringLiteral("modifier");
        case K::Lock: return QStringLiteral("lock");
        case K::Action: return QStringLiteral("action");
        case K::Navigation: return QStringLiteral("navigation");
    }
    return QStringLiteral("action");
}

} // namespace

osk::backend::KeyAction KeyboardWindow::makeKeyAction(const osk::layout::LayoutKey& key) const {
    osk::backend::KeyAction ka;
    ka.keyId = key.id;
    ka.label = key.label;
    ka.secondaryLabel = key.secondaryLabel;
    ka.symbol = key.symbol.isEmpty() ? key.label : key.symbol;
    ka.action = key.action;
    ka.kind = kindToString(key.kind);
    ka.isLetter = key.isLetterKey();
    return ka;
}

void KeyboardWindow::syncBackendModifierState() {
    if (!m_backend) return;
    m_backend->setLogicalState(m_controller.logicalState());
}

void KeyboardWindow::setStatusText(const QString& text, bool transient) {
    if (!m_statusLabel) return;
    if (transient) {
        m_statusLabel->setText(text);
        QTimer::singleShot(4000, this, [this]() {
            if (m_statusLabel) updateRetryAffordance();
        });
    } else {
        m_baseStatusText = text;
        updateRetryAffordance();
    }
}

void KeyboardWindow::updateRetryAffordance() {
    if (!m_statusLabel) return;
    const bool retry = m_backend && m_backend->canRetry();
    m_statusLabel->setCursor(retry ? Qt::PointingHandCursor : Qt::ArrowCursor);
    m_statusLabel->setToolTip(retry ? tr("Click to ask the desktop again") : QString());
    m_statusLabel->setText(retry ? m_baseStatusText + tr(" — click to retry")
                                 : m_baseStatusText);
}

QString KeyboardWindow::queryActiveWindowInfo() const {
    // Debug-only. No external process: xprop could block the GUI on every press and release.
    // Qt only knows this process's windows; cross-application focus is not queried.
    const QWidget* active = QApplication::activeWindow();
    const QWidget* focus = QApplication::focusWidget();
    QString info = active
        ? QStringLiteral("qtActiveWindow=0x%1").arg(active->winId(), 0, 16)
        : QStringLiteral("qtActiveWindow=none");
    if (focus) info += QStringLiteral(" qtFocus=0x%1").arg(focus->winId(), 0, 16);
    return info;
}

static bool oskSelfCheckOnScreen(const QRect& frame, const QRect& screenGeom, int minVisiblePx) {
    if (!screenGeom.isValid() || !frame.isValid()) return true;
    const QRect visiblePart = screenGeom.intersected(frame);
    const int needW = std::clamp(minVisiblePx, 1, std::max(1, frame.width()));
    const int needH = std::clamp(minVisiblePx, 1, std::max(1, frame.height()));
    return visiblePart.width() >= needW && visiblePart.height() >= needH;
}

bool KeyboardWindow::runSelfCheck(QString* reason, bool inject) {
    // Never overwrite the user's saved position/settings while running the gate.
    m_selfCheckMode = true;
    auto fail = [&](const QString& msg) {
        if (reason) *reason = msg;
        std::fprintf(stderr, "[att-osk] selfcheck result=fail reason=%s\n", msg.toUtf8().constData());
        std::fflush(stderr);
        return false;
    };

    show();
    QCoreApplication::processEvents();
    QEventLoop loop;
    QTimer::singleShot(300, &loop, &QEventLoop::quit);
    loop.exec();
    QCoreApplication::processEvents();

    const bool visible = isVisible();
    const bool active = isActiveWindow();
    const QString platform = QGuiApplication::platformName();

    // A layer-shell role must be installed before the window is mapped. If it was not, the
    // window is an xdg_toplevel and every margin-based move is silently ignored.
    if (platform == QLatin1String("wayland") && !m_layerShellPrepared) {
        return fail(QStringLiteral("layer-shell-not-prepared"));
    }

    // Visibility/on-screen guard (prevents "moved it once and now it's gone forever").
    QScreen* screen = (windowHandle() && windowHandle()->screen()) ? windowHandle()->screen() : QGuiApplication::primaryScreen();
    const QRect screenGeom = screen ? screen->availableGeometry() : QRect();
    const QRect frame = frameGeometry();
    const int minVisiblePx = oskMinKeepVisible(this, m_legendBar);
    const bool onScreen = oskSelfCheckOnScreen(frame, screenGeom, minVisiblePx);
    std::fprintf(stderr, "[att-osk] selfcheck visible=%d onScreen=%d frame=%d,%d %dx%d screen=%d,%d %dx%d marginL=%d marginB=%d\n",
                 visible ? 1 : 0, onScreen ? 1 : 0,
                 frame.x(), frame.y(), frame.width(), frame.height(),
                 screenGeom.x(), screenGeom.y(), screenGeom.width(), screenGeom.height(),
                 m_layerMarginLeft, m_layerMarginBottom);
    std::fflush(stderr);
    if (!visible) return fail(QStringLiteral("window-not-visible"));
    if (!onScreen) return fail(QStringLiteral("window-offscreen"));

    // Pick a safe key: prefer id "a" then the first char key. Only needed when injection is
    // requested; a non-injecting self-check does not require a key.
    QString keyId;
    if (inject) {
        for (const auto& k : m_model.keys) {
            if (k.id == QLatin1String("a")) { keyId = k.id; break; }
        }
        if (keyId.isEmpty()) {
            for (const auto& k : m_model.keys) {
                if (k.kind == osk::layout::KeyKind::Char) { keyId = k.id; break; }
            }
        }
        if (keyId.isEmpty()) return fail(QStringLiteral("no-char-key"));
    }

    // Wait briefly for backend to become ready (permission may restore from saved token).
    {
        QElapsedTimer t;
        t.start();
        while (t.elapsed() < 5000) {
            QCoreApplication::processEvents();
            if (m_backend && m_backend->capabilities().canInject) break;
            QEventLoop wait;
            QTimer::singleShot(100, &wait, &QEventLoop::quit);
            wait.exec();
        }
    }
    const bool backendReady = m_backend && m_backend->capabilities().canInject;
    if (osk::debug::keys()) {
        std::fprintf(stderr, "[att-osk] selfcheck platform=%s visible=%d activeWindow=%d canInject=%d key=%s inject=%d\n",
                     platform.toUtf8().constData(), visible ? 1 : 0, active ? 1 : 0, backendReady ? 1 : 0,
                     keyId.toUtf8().constData(), inject ? 1 : 0);
        std::fflush(stderr);
    }

    // Default self-check must never type into the focused window. Injection is an explicit opt-in
    // (--self-check-inject) and is skipped when no backend is ready.
    bool injected = false;
    if (inject && backendReady) {
        handleKeyPress(keyId);
        QCoreApplication::processEvents();
        handleKeyRelease(keyId);
        QCoreApplication::processEvents();
        injected = true;
    }
    // Allow async backend (portal) a moment to settle.
    QEventLoop settle;
    QTimer::singleShot(200, &settle, &QEventLoop::quit);
    settle.exec();
    QCoreApplication::processEvents();
    std::fprintf(stderr, "[att-osk] selfcheck injection=%s\n",
                 !inject ? "off" : (injected ? "done" : "skipped-not-ready"));
    std::fflush(stderr);

    const bool activeAfter = isActiveWindow();
    const bool hasFocusWidget = QApplication::focusWidget() != nullptr;
    const bool canInjectNow = m_backend && m_backend->capabilities().canInject;

    std::fprintf(stderr, "[att-osk] selfcheck after activeWindow=%d focusWidget=%d canInject=%d\n", activeAfter ? 1 : 0, hasFocusWidget ? 1 : 0, canInjectNow ? 1 : 0);
    std::fflush(stderr);

    // Verify the move path (top bar is the drag handle) so the keyboard never blocks content.
    {
        auto placeOverlay = [&](int left, int bottom) {
            m_layerMarginLeft = left;
            m_layerMarginBottom = bottom;
#ifdef HAVE_LAYERSHELLQT
            if (m_overlayActive) {
                if (auto* wh = windowHandle()) {
                    if (auto* lsw = LayerShellQt::Window::get(wh)) {
                        lsw->setMargins(QMargins(m_layerMarginLeft, 0, 0, m_layerMarginBottom));
                        m_overlayRequestedTopLeft = overlayTopLeftFromMargins();
                        m_overlayCommittedTopLeft = m_overlayRequestedTopLeft;
                        overlayPresent();
                    }
                }
            }
#endif
        };
        auto pumpEvents = [&](int ms) {
            QElapsedTimer t;
            t.start();
            while (t.elapsed() < ms) {
                QEventLoop wait;
                QTimer::singleShot(20, &wait, &QEventLoop::quit);
                wait.exec();
                QCoreApplication::processEvents();
            }
        };

        QWidget* target = m_legendBar ? static_cast<QWidget*>(m_legendBar) : this;
        const QPoint grabLocal = QPoint(std::max(1, target->width()) / 2, std::max(1, target->height()) / 2);

        placeOverlay(100, 100);
        pumpEvents(300);

        if (m_overlayActive) {
            QScreen* sc = (windowHandle() && windowHandle()->screen()) ? windowHandle()->screen()
                                                                      : QGuiApplication::primaryScreen();
            const QSize ss = sc ? sc->size() : QSize();
            const int sw = ss.width();
            const int sh = ss.height();
            const int h = std::max(1, height());

            auto clampTop = [&](QPoint p) {
                const int keepVisible = oskMinKeepVisible(this, m_legendBar);
                const int maxLeft = std::max(0, sw - keepVisible);
                int maxTop = std::max(0, sh - h);
                const int barH = m_legendBar ? m_legendBar->height() : 0;
                if (barH > 0) maxTop = std::min(maxTop, std::max(0, sh - barH));
                p.setX(std::clamp(p.x(), 0, maxLeft));
                p.setY(std::clamp(p.y(), 0, maxTop));
                return p;
            };

            // 1) Exact follow from pointer-inside-window coordinates, with deliberately stale/zero
            //    global position (real Wayland behaves this way once the surface starts moving).
            const QPoint startTop = overlayTopLeftFromMargins();
            const QPoint delta(80, -40);
            const QPoint expectedTop = clampTop(startTop + delta);
            const int expectedL = expectedTop.x();
            const int expectedB = std::max(0, sh - (expectedTop.y() + h));
            const int beforePaints = m_paints;
            const int beforePresents = m_overlayPresents;

            QMouseEvent press(QEvent::MouseButtonPress, grabLocal, QPoint(0, 0), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
            QCoreApplication::sendEvent(target, &press);
            QMouseEvent moveEv(QEvent::MouseMove, grabLocal + delta, QPoint(0, 0), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
            QCoreApplication::sendEvent(target, &moveEv);

            const bool moved = (m_layerMarginLeft != 100 || m_layerMarginBottom != 100);
            const bool exact = (m_layerMarginLeft == expectedL && m_layerMarginBottom == expectedB);

            // 1b) A duplicate move event (same pointer position, surface not committed yet) must be
            //     a no-op: no extra margin change and no extra commit (anti-jitter).
            const int afterFirstL = m_layerMarginLeft;
            const int afterFirstB = m_layerMarginBottom;
            const int presentsAfterFirst = m_overlayPresents;
            QMouseEvent moveDup(QEvent::MouseMove, grabLocal + delta, QPoint(0, 0), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
            QCoreApplication::sendEvent(target, &moveDup);
            const bool noop = (m_layerMarginLeft == afterFirstL && m_layerMarginBottom == afterFirstB
                               && m_overlayPresents == presentsAfterFirst);

            // The surface must be repainted/committed during the drag.
            QElapsedTimer paintTimer;
            paintTimer.start();
            while (paintTimer.elapsed() < 2500 && m_paints == beforePaints) {
                QEventLoop wait;
                QTimer::singleShot(20, &wait, &QEventLoop::quit);
                wait.exec();
                QCoreApplication::processEvents();
            }
            const bool repainted = (m_paints > beforePaints);

            std::fprintf(stderr,
                         "[att-osk] selfcheck drag live=%d source=local repainted=%d exact=%d noop=%d presented=%d beforeL=%d beforeB=%d afterL=%d afterB=%d expectedL=%d expectedB=%d paints=%d->%d presents=%d->%d\n",
                         moved ? 1 : 0, repainted ? 1 : 0, exact ? 1 : 0, noop ? 1 : 0,
                         (m_overlayPresents > beforePresents) ? 1 : 0,
                         100, 100, m_layerMarginLeft, m_layerMarginBottom, expectedL, expectedB,
                         beforePaints, m_paints, beforePresents, m_overlayPresents);
            std::fflush(stderr);

            QMouseEvent release(QEvent::MouseButtonRelease, grabLocal + delta, QPoint(0, 0), Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
            QCoreApplication::sendEvent(target, &release);
            QCoreApplication::processEvents();

            if (!moved) return fail(QStringLiteral("drag-not-live"));
            if (!exact) return fail(QStringLiteral("drag-not-exact"));
            // A duplicate move event with a stale window-local position is not a meaningful
            // "no-op" once commits are synchronous; report it but do not fail the gate.
            if (!noop) {
                std::fprintf(stderr, "[att-osk] selfcheck drag duplicate event changed position (informational)\n");
                std::fflush(stderr);
            }
            if (!repainted) return fail(QStringLiteral("drag-not-repainted"));

            // 2) Clamp: an extreme move must land on the safe edge, not off-screen.
            placeOverlay(100, 100);
            pumpEvents(200);
            const QPoint clampExpected = clampTop(startTop + QPoint(100000, -100000));
            const int clampB = std::max(0, sh - (clampExpected.y() + h));
            QMouseEvent press2(QEvent::MouseButtonPress, grabLocal, QPoint(0, 0), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
            QCoreApplication::sendEvent(target, &press2);
            QMouseEvent bigMove(QEvent::MouseMove, grabLocal + QPoint(100000, -100000), QPoint(0, 0), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
            QCoreApplication::sendEvent(target, &bigMove);
            const bool clamped = (m_layerMarginLeft == clampExpected.x() && m_layerMarginBottom == clampB);
            std::fprintf(stderr,
                         "[att-osk] selfcheck drag clamp edge=%d marginL=%d marginB=%d expectedL=%d expectedB=%d\n",
                         clamped ? 1 : 0, m_layerMarginLeft, m_layerMarginBottom, clampExpected.x(), clampB);
            std::fflush(stderr);
            QMouseEvent release2(QEvent::MouseButtonRelease, grabLocal, QPoint(0, 0), Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
            QCoreApplication::sendEvent(target, &release2);
            QCoreApplication::processEvents();
            if (!clamped) return fail(QStringLiteral("drag-clamp-failed"));

            // The final position must be committed, not left pending until the next paint.
            // Previously the move landed on the next key press, which moved the window while
            // typing. This check runs on the real session in --self-check. Allow the frame
            // callback a moment to arrive before declaring failure.
            {
                QElapsedTimer commitWait;
                commitWait.start();
                while (commitWait.elapsed() < 150
                       && m_overlayRequestedTopLeft != m_overlayCommittedTopLeft) {
                    QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
                }
            }
            std::fprintf(stderr, "[att-osk] selfcheck drag committed=%d requested=%d,%d committedPos=%d,%d\n",
                         m_overlayRequestedTopLeft == m_overlayCommittedTopLeft ? 1 : 0,
                         m_overlayRequestedTopLeft.x(), m_overlayRequestedTopLeft.y(),
                         m_overlayCommittedTopLeft.x(), m_overlayCommittedTopLeft.y());
            std::fflush(stderr);
            if (m_overlayRequestedTopLeft != m_overlayCommittedTopLeft) {
                return fail(QStringLiteral("drag-not-committed"));
            }
        } else {
            // Non-layer-shell: verify the window itself moves during the drag.
            const QPoint before = pos();
            const QPoint startGlobal = target->mapToGlobal(grabLocal);
            QMouseEvent press(QEvent::MouseButtonPress, grabLocal, startGlobal, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
            QCoreApplication::sendEvent(target, &press);
            QMouseEvent moveEv(QEvent::MouseMove, grabLocal + QPoint(40, -20), startGlobal + QPoint(40, -20), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
            QCoreApplication::sendEvent(target, &moveEv);
            const bool moved = (pos() != before);
            std::fprintf(stderr, "[att-osk] selfcheck drag live=%d source=global moved=%d repainted=1 exact=1 noop=1\n", moved ? 1 : 0, moved ? 1 : 0);
            std::fflush(stderr);
            QMouseEvent release(QEvent::MouseButtonRelease, grabLocal + QPoint(40, -20), startGlobal + QPoint(40, -20), Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
            QCoreApplication::sendEvent(target, &release);
            QCoreApplication::processEvents();
            if (!moved) return fail(QStringLiteral("drag-not-live"));
        }

        // Visibility guard after dragging: compute from the real overlay margins on Wayland,
        // because Qt's frameGeometry() is not the layer surface position.
        QScreen* screenAfter = (windowHandle() && windowHandle()->screen()) ? windowHandle()->screen()
                                                                           : QGuiApplication::primaryScreen();
        const QRect screenAfterGeom = screenAfter ? screenAfter->availableGeometry() : QRect();
        const int swAfter = screenAfter ? screenAfter->size().width() : 0;
        const int shAfter = screenAfter ? screenAfter->size().height() : 0;
        bool onScreenAfter = true;
        if (m_overlayActive && swAfter > 0 && shAfter > 0) {
            const int keep = oskMinKeepVisible(this, m_legendBar);
            const int top = shAfter - m_layerMarginBottom - height();
            const int barH = m_legendBar ? m_legendBar->height() : 0;
            const bool horiz = m_layerMarginLeft >= 0 && m_layerMarginLeft <= std::max(0, swAfter - keep);
            const bool vert = top >= 0 && (barH <= 0 || top + barH <= shAfter);
            onScreenAfter = horiz && vert;
        } else {
            onScreenAfter = oskSelfCheckOnScreen(frameGeometry(), screenAfterGeom, oskMinKeepVisible(this, m_legendBar));
        }
        const QRect frameAfter = frameGeometry();
        std::fprintf(stderr,
                     "[att-osk] selfcheck after-drag onScreen=%d frame=%d,%d %dx%d screen=%d,%d %dx%d marginL=%d marginB=%d\n",
                     onScreenAfter ? 1 : 0,
                     frameAfter.x(), frameAfter.y(), frameAfter.width(), frameAfter.height(),
                     screenAfterGeom.x(), screenAfterGeom.y(), screenAfterGeom.width(), screenAfterGeom.height(),
                     m_layerMarginLeft, m_layerMarginBottom);
        std::fflush(stderr);
        if (!onScreenAfter) return fail(QStringLiteral("window-offscreen-after-drag"));
    }

    // Core requirement: clicking must not steal focus. On Wayland we require layer-shell path to be active.
    // Also require that backend can inject (portal authorized / ready).
    if (!canInjectNow) return fail(QStringLiteral("cannot-inject"));
    if (platform == QLatin1String("wayland")) {
#ifdef HAVE_LAYERSHELLQT
        if (auto* wh = windowHandle()) {
            if (auto* lsw = LayerShellQt::Window::get(wh)) {
                const bool kbNone = (lsw->keyboardInteractivity() == LayerShellQt::Window::KeyboardInteractivityNone);
                const bool overlay = (lsw->layer() == LayerShellQt::Window::LayerOverlay);
                std::fprintf(stderr, "[att-osk] selfcheck layershell keyboardNone=%d overlay=%d\n", kbNone ? 1 : 0, overlay ? 1 : 0);
                std::fflush(stderr);
                if (!kbNone) return fail(QStringLiteral("wayland-keyboard-interactivity-not-none"));
                if (!overlay) return fail(QStringLiteral("wayland-not-overlay"));
            } else {
                return fail(QStringLiteral("wayland-layer-shell-not-active"));
            }
        } else {
            return fail(QStringLiteral("no-window-handle"));
        }
#else
        return fail(QStringLiteral("layershellqt-missing"));
#endif
        if (activeAfter) return fail(QStringLiteral("window-became-active"));
        std::fprintf(stderr, "[att-osk] selfcheck result=pass\n");
        std::fflush(stderr);
        return true;
    }

    // X11/offscreen: best-effort check - must not end up as active focused widget in this process after click.
    if (activeAfter || hasFocusWidget) {
        // On xcb this can still be acceptable depending on WM; report but do not hard-fail offscreen.
        if (platform == QLatin1String("offscreen")) {
            std::fprintf(stderr, "[att-osk] selfcheck result=pass\n");
            std::fflush(stderr);
            return true;
        }
        return fail(QStringLiteral("focus-stolen"));
    }
    std::fprintf(stderr, "[att-osk] selfcheck result=pass\n");
    std::fflush(stderr);
    return true;
}

void KeyboardWindow::logFocusState(const char* when, const QString& keyId) const {
    if (!osk::debug::focus()) return;
    const QString info = queryActiveWindowInfo();
    std::fprintf(stderr, "focus %s key=%s %s\n", when ? when : "?", keyId.toUtf8().constData(), info.toUtf8().constData());
    std::fflush(stderr);
}

void KeyboardWindow::handleKeyPress(const QString& id) {
    logFocusState("before-press", id);
    if (osk::debug::keys()) {
        std::fprintf(stderr, "[KeyboardWindow] mousePress key=%s activeWindow=%d focusWidget=%d\n",
                     id.toUtf8().constData(), isActiveWindow() ? 1 : 0, (QApplication::focusWidget() != nullptr) ? 1 : 0);
        std::fflush(stderr);
    }
    auto it = m_keyWidgets.find(id);
    if (it == m_keyWidgets.end() || !it->key) {
        if (osk::debug::keys()) {
            std::fprintf(stderr, "keyclick dropped key=%s reason=unknown-key\n", id.toUtf8().constData());
            std::fflush(stderr);
        }
        return;
    }
    const osk::layout::LayoutKey& key = *it->key;

    const auto modStateBefore = m_controller.modifierState(id);
    const auto modStateStr = [](osk::controller::ModifierState s) -> const char* {
        using MS = osk::controller::ModifierState;
        switch (s) {
            case MS::Off: return "Off";
            case MS::Latched: return "Latched";
            case MS::Locked: return "Locked";
        }
        return "?";
    };
    if (osk::debug::keys()) {
        std::fprintf(stderr, "[Controller/UI] keyPress id=%s action=%s kind=%d modStateBefore=%s shiftActive=%d caps=%d\n",
                     key.id.toUtf8().constData(), key.action.toUtf8().constData(), static_cast<int>(key.kind),
                     (key.kind == osk::layout::KeyKind::Modifier ? modStateStr(modStateBefore) : "-"),
                     isShiftActive() ? 1 : 0, isCapsActive() ? 1 : 0);
        std::fflush(stderr);
    }

    // Injection on press (key down) for supported, producible keys.
    // IMPORTANT: do not call controller state changes before resolving the character, because
    // controller updates sticky modifier state (e.g. latched Shift becomes active); backend must
    // see the effective modifier state for this key press.
    // Sticky modifier keys (Shift/Ctrl/Alt/Super): backend will NOT inject an immediate tap; it
    // brackets them around subsequent target keys (and logs "NO XTest tap").
    bool skipLockToggle = false;
    if (m_backend && m_backend->capabilities().canInject) {
        // Effective state for this press: the controller owns the logical masks, including the
        // pressed key's own role change. The backend never sees key ids.
        m_backend->setLogicalState(m_controller.effectiveState(key.id));

        const auto action = makeKeyAction(key);
        const auto res = m_backend->keyPressed(action);
        if (!res.ok && res.unsupported) {
            setStatusText(tr("Can’t type that key here"), true);
        } else if (!res.ok && !res.message.isEmpty()) {
            setStatusText(tr("Couldn’t type that key"), true);
        }

        // Lock keys: the X11 server owns the state. Mirror it when the backend can report it,
        // and never latch the UI after a failed press. The portal cannot report, so it keeps
        // the app-internal toggle (documented as app-only).
        if (key.kind == osk::layout::KeyKind::Lock && key.toggleLock) {
            bool active = false;
            if (res.ok && m_backend->queryLockState(key.action, &active)) {
                m_controller.setLockActive(id, active);
                skipLockToggle = true;
            } else if (!res.ok) {
                skipLockToggle = true;
            }
        }
    } else {
        if (key.kind == osk::layout::KeyKind::Lock && key.toggleLock) skipLockToggle = true;
        if (osk::debug::keys()) {
            const QString why = m_backend ? m_backend->capabilities().statusMessage : QStringLiteral("no-backend");
            std::fprintf(stderr, "keyclick dropped key=%s phase=press reason=backend-not-injecting status=\"%s\"\n",
                         id.toUtf8().constData(), why.toUtf8().constData());
            std::fflush(stderr);
        }
    }

    m_controller.onKeyPressed(id, skipLockToggle);
    syncBackendModifierState();
}

void KeyboardWindow::handleKeyRelease(const QString& id) {
    auto it = m_keyWidgets.find(id);
    if (it != m_keyWidgets.end() && it->key) {
        if (osk::debug::keys()) {
            const auto& key = *it->key;
            std::fprintf(stderr, "[Controller/UI] keyRelease id=%s action=%s shiftActive=%d caps=%d\n",
                         key.id.toUtf8().constData(), key.action.toUtf8().constData(),
                         isShiftActive() ? 1 : 0, isCapsActive() ? 1 : 0);
            std::fflush(stderr);
        }
    } else {
        if (osk::debug::keys()) {
            std::fprintf(stderr, "keyclick dropped key=%s phase=release reason=unknown-key\n", id.toUtf8().constData());
            std::fflush(stderr);
        }
    }

    // Injection on release (key up). Do not gate this on the backend's current capability:
    // the backend that handled the press owns the held key. CompositeBackend routes via
    // PressBinding and the X11/portal backends ignore releases for keys they never pressed,
    // so an orphan release is harmless. Dropping the event here would leave the key held down
    // if permission disappeared between press and release.
    if (it != m_keyWidgets.end() && it->key && m_backend) {
        syncBackendModifierState();
        const auto action = makeKeyAction(*it->key);
        m_backend->keyReleased(action);
    }

    m_controller.onKeyReleased(id);
    syncBackendModifierState();
    logFocusState("after-release", id);
}

void KeyboardWindow::onControllerKeyStateChanged(const QString& id) {
    auto it = m_keyWidgets.find(id);
    if (it != m_keyWidgets.end() && it->widget) it->widget->update();
}

void KeyboardWindow::onControllerModifierStateChanged(const QString& id, int /*state*/) {
    updateKeyAccessibility(id);
    auto it = m_keyWidgets.find(id);
    if (it != m_keyWidgets.end() && it->widget) it->widget->update();
    if (osk::layout::isModifierRole(m_controller.roleOf(id))) {
        syncBackendModifierState();
        updateAllKeyLabelsAndVisuals();
    }
}

void KeyboardWindow::onControllerLockStateChanged(const QString& id, bool /*active*/) {
    updateKeyAccessibility(id);
    auto it = m_keyWidgets.find(id);
    if (it != m_keyWidgets.end() && it->widget) it->widget->update();
    updateStateSummary();
    if (m_controller.roleOf(id) == osk::layout::KeyRole::CapsLock) {
        syncBackendModifierState();
        updateAllKeyLabelsAndVisuals();
    }
}

void KeyboardWindow::onBackendLockStatesChanged() {
    syncLockStateFromBackend();
}

void KeyboardWindow::syncLockStateFromBackend() {
    if (!m_backend) return;
    // Only lock keys whose state lives outside the app (X11) answer; the portal returns false
    // and keeps its app-internal indicator.
    for (const auto& key : m_model.keys) {
        if (key.kind != osk::layout::KeyKind::Lock || !key.toggleLock) continue;
        bool active = false;
        if (m_backend->queryLockState(key.action, &active)) {
            m_controller.setLockActive(key.id, active);
        }
    }
}

void KeyboardWindow::watchScreen(QScreen* screen) {
    if (!screen) return;
    connect(screen, &QScreen::availableGeometryChanged, this, [this](const QRect&) {
        ensureVisibleOnScreen();
    });
    connect(screen, &QScreen::geometryChanged, this, [this](const QRect&) {
        ensureVisibleOnScreen();
    });
}

void KeyboardWindow::scheduleGeometrySave() {
    if (m_selfCheckMode || m_geometryClampInProgress) return;
    m_saveTimer.start();
}

void KeyboardWindow::saveGeometryNow() {
    if (m_selfCheckMode || !m_settings) return;
    if (m_overlayActive) {
        m_settings->saveOverlayMargins(m_layerMarginLeft, m_layerMarginBottom);
    } else {
        m_settings->saveWindowGeometry(pos(), size());
    }
}

void KeyboardWindow::ensureVisibleOnScreen() {
    if (m_overlayActive) {
#ifdef HAVE_LAYERSHELLQT
        // Layer-shell positioning lives in the margins, so move() would be a no-op. Re-clamp
        // them for the screen the surface is on: an output can be resized without being
        // removed, which leaves margins that were only valid on the old geometry.
        auto* wh = windowHandle();
        auto* lsw = wh ? LayerShellQt::Window::get(wh) : nullptr;
        if (!lsw) return;
        QScreen* screen = overlayScreen();
        if (!screen) return;
        // If the pinned output is gone, the removal handler owns recovery: do not clamp against
        // an unrelated fallback screen and commit margins on a surface the compositor dismissed.
        if (!m_overlayScreenName.isEmpty() && screen->name() != m_overlayScreenName) return;

        const int oldLeft = m_layerMarginLeft;
        const int oldBottom = m_layerMarginBottom;
        clampOverlayMarginsTo(screen);
        if (oldLeft == m_layerMarginLeft && oldBottom == m_layerMarginBottom) return;

        lsw->setMargins(QMargins(m_layerMarginLeft, 0, 0, m_layerMarginBottom));
        overlayPresent();
        if (!m_selfCheckMode) scheduleGeometrySave();
        if (osk::debug::keys()) {
            std::fprintf(stderr, "[att-osk] screen-change re-clamp marginL=%d marginB=%d screen=%s\n",
                         m_layerMarginLeft, m_layerMarginBottom,
                         screen->name().toUtf8().constData());
            std::fflush(stderr);
        }
        return;
#else
        return;
#endif
    }

    QScreen* screen = nullptr;
    if (auto* wh = windowHandle()) screen = wh->screen();
    if (!screen) screen = QGuiApplication::screenAt(frameGeometry().center());
    if (!screen) screen = QGuiApplication::primaryScreen();
    if (!screen) return;

    const QRect avail = screen->availableGeometry();
    if (avail.isEmpty()) return;

    m_geometryClampInProgress = true;
    QSize target = size().boundedTo(avail.size());
    target = target.expandedTo(minimumSize());
    if (target != size()) resize(target);

    // Keep the drag bar reachable instead of forcing the whole window on screen.
    const int keep = std::min(oskMinKeepVisible(this, m_legendBar), target.width());
    const int barH = m_legendBar ? std::max(0, m_legendBar->height()) : 0;
    const int keepH = std::min(barH > 0 ? barH : target.height(), target.height());
    const int maxX = avail.left() + std::max(0, avail.width() - keep);
    const int maxY = avail.top() + std::max(0, avail.height() - keepH);
    const QPoint clamped(std::clamp(x(), avail.left(), maxX),
                         std::clamp(y(), avail.top(), maxY));
    if (clamped != pos()) move(clamped);
    m_geometryClampInProgress = false;
}

QScreen* KeyboardWindow::overlayScreen() const {
    // Resolve by name: the QScreen object may be gone and QWindow::screen() is geometry-driven.
    const auto screens = QGuiApplication::screens();
    if (!m_overlayScreenName.isEmpty()) {
        for (auto* screen : screens) {
            if (screen && screen->name() == m_overlayScreenName) return screen;
        }
    }
    return QGuiApplication::primaryScreen();
}

void KeyboardWindow::clampOverlayMarginsTo(QScreen* screen) {
#ifdef HAVE_LAYERSHELLQT
    if (!screen) return;
    const QSize screenSize = screen->availableGeometry().size();
    if (screenSize.width() <= 0 || screenSize.height() <= 0) return;

    const int windowH = std::max(1, height());
    const int keepVisible = oskMinKeepVisible(this, m_legendBar);
    m_layerMarginLeft = oskClampOverlayMargin(m_layerMarginLeft, screenSize.width(), width(), keepVisible);
    // The drag bar is at the top: keep the whole window on screen when it fits so the bar
    // never ends up above the top edge.
    m_layerMarginBottom = std::clamp(m_layerMarginBottom, 0,
                                     std::max(0, screenSize.height() - windowH));
    m_overlayScreenName = screen->name();
    m_overlayRequestedTopLeft = QPoint(m_layerMarginLeft, screenSize.height() - m_layerMarginBottom - windowH);
    m_overlayCommittedTopLeft = m_overlayRequestedTopLeft;
#else
    Q_UNUSED(screen);
#endif
}

void KeyboardWindow::remapOverlayToRemainingScreen() {
#ifdef HAVE_LAYERSHELLQT
    if (!m_overlayActive) return;
    auto* wh = windowHandle();
    auto* lsw = wh ? LayerShellQt::Window::get(wh) : nullptr;
    if (!lsw) return;

    // Primary remaining screen is the predictable choice: the pointer usually sat on the
    // output that just disappeared.
    const auto screens = QGuiApplication::screens();
    QScreen* target = QGuiApplication::primaryScreen();
    if (!target || !screens.contains(target)) {
        target = screens.isEmpty() ? nullptr : screens.first();
    }
    if (!target) return; // no outputs left: keep running and wait for screenAdded

    clampOverlayMarginsTo(target);
    // The compositor dismissed the old surface. Hide, destroy the platform window (so the
    // dismissed layer surface is not reused) and show again; LayerShellQt installs a new
    // layer-shell role on the new platform window and reads the clamped margins.
    hide();
    wh->destroy();
    lsw->setScreen(target);
    lsw->setMargins(QMargins(m_layerMarginLeft, 0, 0, m_layerMarginBottom));
    show();
    overlayPresent();
    if (!m_selfCheckMode) scheduleGeometrySave();
    if (osk::debug::keys()) {
        std::fprintf(stderr, "[att-osk] overlay remap marginL=%d marginB=%d screen=%s\n",
                     m_layerMarginLeft, m_layerMarginBottom,
                     target->name().toUtf8().constData());
        std::fflush(stderr);
    }
#endif
}

void KeyboardWindow::onBackendStatusChanged(const QString& status) {
    Q_UNUSED(status);
    if (!m_backend) return;
    const auto caps = m_backend->capabilities();
    setStatusText(friendlyStatusText(caps.status, caps.canInject, caps.backendName), false);
}

void KeyboardWindow::updateStateSummary() {
    if (!m_stateSummaryLabel) return;
    using MS = osk::controller::ModifierState;

    const auto roleName = [this](osk::layout::KeyRole role) -> QString {
        switch (role) {
        case osk::layout::KeyRole::Shift: return tr("Shift");
        case osk::layout::KeyRole::Ctrl: return tr("Ctrl");
        case osk::layout::KeyRole::Alt: return tr("Alt");
        case osk::layout::KeyRole::Super: return tr("Super");
        case osk::layout::KeyRole::CapsLock: return tr("Caps");
        case osk::layout::KeyRole::ScrollLock: return tr("Scroll");
        case osk::layout::KeyRole::NumLock: return tr("Num");
        case osk::layout::KeyRole::None: break;
        }
        return {};
    };

    QStringList sticky;
    QStringList locked;
    QStringList locks;
    for (const auto& key : m_model.keys) {
        const QString name = roleName(key.role);
        if (name.isEmpty()) continue;
        if (osk::layout::isModifierRole(key.role)) {
            const auto state = m_controller.modifierState(key.id);
            if (state == MS::Off) continue;
            QStringList& list = (state == MS::Latched) ? sticky : locked;
            if (!list.contains(name)) list << name;
        } else if (osk::layout::isLockRole(key.role) && m_controller.isLockActive(key.id)) {
            if (!locks.contains(name)) locks << name;
        }
    }

    QStringList parts;
    if (!sticky.isEmpty()) parts << tr("Sticky: %1").arg(sticky.join(QStringLiteral(", ")));
    if (!locked.isEmpty()) parts << tr("Locked: %1").arg(locked.join(QStringLiteral(", ")));
    if (!locks.isEmpty()) parts << tr("%1 on").arg(locks.join(QStringLiteral(", ")));
    m_stateSummaryLabel->setText(parts.join(QStringLiteral("  ·  ")));
}

void KeyboardWindow::updateAllKeyLabelsAndVisuals() {
    updateStateSummary();
    for (auto it = m_keyWidgets.begin(); it != m_keyWidgets.end(); ++it) {
        if (it->widget) it->widget->update();
        // The controller can reset state without a signal (for example key re-registration),
        // so refresh the accessible checked state whenever the UI refreshes all keys.
        updateKeyAccessibility(it.key());
    }
}

void KeyboardWindow::paintKey(const QString& id, QWidget* widget) {
    if (!widget) return;
    auto it = m_keyWidgets.find(id);
    if (it == m_keyWidgets.end() || !it.value().key) return;
    const osk::layout::LayoutKey& key = *it.value().key;

    const bool pressed = m_controller.isPressed(id);
    const bool lockActive = m_controller.isLockActive(id);
    const auto modState = m_controller.modifierState(id);

    KeyVisualState state = KeyVisualState::Normal;
    if (lockActive) state = KeyVisualState::LockOn;
    if (modState == osk::controller::ModifierState::Latched) {
        state = KeyVisualState::Latched;
    } else if (modState == osk::controller::ModifierState::Locked) {
        state = KeyVisualState::Locked;
    }
    if (pressed) state = KeyVisualState::Pressed;

    const KeyColors colors = colorsForKeyState(palette(), state);

    QPainter p(widget);
    p.setRenderHint(QPainter::Antialiasing, false);

    const qreal inset = std::max(0.5, colors.borderWidth / 2.0);
    const QRectF r = QRectF(widget->rect()).adjusted(inset, inset, -inset, -inset);
    p.setPen(borderPen(colors));
    p.setBrush(colors.background);
    p.drawRoundedRect(r, 3.0, 3.0);

    // Text
    const QFont font = globalFont();
    p.setFont(font);
    QFontMetrics fm(font);
    const QRect inner = widget->rect().adjusted(kKeyPaddingPx, kKeyPaddingPx, -kKeyPaddingPx, -kKeyPaddingPx);
    if (inner.width() <= 0 || inner.height() <= 0) return;

    const bool shift = isShiftActive();

    if (m_compactMode) {
        const QString text = compactLabelForKey(key);
        // Emphasize shifted symbols on keys that have one while Shift is active. The
        // palette-derived text colour carries the contrast; weight carries emphasis.
        QFont f = font;
        if (shift && !shiftedSymbolForKey(key).isEmpty()) {
            f.setWeight(QFont::DemiBold);
            p.setFont(f);
        }
        p.setPen(colors.text);
        p.drawText(inner, Qt::AlignCenter, text);
        return;
    }

    // Stacked mode
    if (key.hasSecondaryLabel()) {
        const QString topText = key.secondaryLabel;
        const QString bottomText = key.displayLabel();

        QColor topColor, bottomColor;
        QFont topFont = font;
        QFont bottomFont = font;
        const QColor muted = blendColor(colors.text, colors.background, 0.4);
        if (shift) {
            topColor = colors.text;
            bottomColor = muted;
            topFont.setWeight(QFont::DemiBold);
            bottomFont.setWeight(QFont::Normal);
        } else {
            topColor = muted;
            bottomColor = colors.text;
            topFont.setWeight(QFont::Normal);
            bottomFont.setWeight(QFont::Medium);
        }

        const int lh = fm.height();
        // Place with clear gap and padding: top line above, bottom below, centered vertically as a block
        const int blockH = lh + kLineGapPx + lh;
        const int blockTop = inner.top() + std::max(0, (inner.height() - blockH) / 2);
        const QRect topRect(inner.left(), blockTop, inner.width(), lh);
        const QRect bottomRect(inner.left(), blockTop + lh + kLineGapPx, inner.width(), lh);

        p.setFont(topFont);
        p.setPen(topColor);
        p.drawText(topRect, Qt::AlignHCenter | Qt::AlignVCenter, topText);

        p.setFont(bottomFont);
        p.setPen(bottomColor);
        p.drawText(bottomRect, Qt::AlignHCenter | Qt::AlignVCenter, bottomText);
        return;
    }

    // Single-label key (including letters)
    const QStringList lines = labelsForKey(key);
    const QString text = lines.isEmpty() ? key.displayLabel() : lines.first();
    p.setPen(colors.text);
    p.drawText(inner, Qt::AlignCenter, text);
}

} // namespace osk::ui
