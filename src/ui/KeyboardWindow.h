#pragma once

#include <QHash>
#include <QMainWindow>
#include <QString>
#include <QFont>
#include <QTimer>
#include <memory>

#include "layout/LayoutModel.h"
#include "controller/KeyboardController.h"
#include "settings/SettingsManager.h"
#include "backend/interface/InputBackend.h"

class QWidget;
class QEvent;
class QHideEvent;
class QResizeEvent;
class QMoveEvent;
class QShowEvent;
class QLabel;
class QEnterEvent;
class QMouseEvent;

namespace osk::ui {

struct KeyRect {
    int x = 0;
    int y = 0;
    int w = 0;
    int h = 0;
};

class KeyboardWindow : public QMainWindow {
    Q_OBJECT

public:
    explicit KeyboardWindow(const osk::layout::LayoutModel& model,
                            std::shared_ptr<osk::backend::InputBackend> backend = nullptr,
                            osk::settings::SettingsManager* settings = nullptr,
                            QWidget* parent = nullptr);

    static constexpr int kLegendHeightPx = 24;
    static constexpr int kKeyPaddingPx = 3;
    static constexpr int kLineGapPx = 2;
    static constexpr int kHysteresisPx = 3;

    int minClientWidth() const { return m_minClientW; }
    int minClientHeight() const { return m_minClientH; }
    int defaultClientWidth() const { return m_defaultClientW; }
    int defaultClientHeight() const { return m_defaultClientH; }

    double minScale() const { return m_minScale; }
    double defaultScale() const { return m_defaultScale; }
    double stackedThresholdScale() const { return m_stackedThresholdScale; }
    double totalKeyWidthU() const { return m_totalKeyWidthU; }
    double totalKeyHeightU() const { return m_totalKeyHeightU; }
    double currentScale() const { return m_scale; }

    bool isCompactMode() const { return m_compactMode; }
    int globalFontPixelSize() const { return m_fontPx; }
    QFont globalFont() const;

    // Height a 1u key needs for stacked labels at this scale, using the window's own font.
    // Exposed so tests derive their expectations from the same measurement the window uses.
    int stackedNeedPxForScale(double scale) const;

    KeyRect keyRect(const QString& id) const;
    QStringList currentDisplayLines(const QString& id) const;
    void setShiftActiveForTest(bool latched); // for deterministic visual/logic tests
    void forceLayoutUpdate() { relayoutKeys(); }

    // Self-check support (no typed content logged). By default it never injects a key; pass
    // inject=true (the --self-check-inject flag) to exercise the real injection path.
    bool runSelfCheck(QString* reason, bool inject = false);

protected:
    bool event(QEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;
    void moveEvent(QMoveEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void showEvent(QShowEvent* event) override;
    void hideEvent(QHideEvent* event) override;
    void closeEvent(QCloseEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;

private slots:
    void onControllerKeyStateChanged(const QString& id);
    void onControllerModifierStateChanged(const QString& id, int state);
    void onControllerLockStateChanged(const QString& id, bool active);
    void onBackendStatusChanged(const QString& status);
    void onBackendLockStatesChanged();

private:
    friend class KeyWidget;

    struct KeyWidgets {
        QWidget* widget = nullptr;
        const osk::layout::LayoutKey* key = nullptr;
        KeyRect rect;
    };

    void buildUi();
    void applyWindowHints();
    void applyPlatformWindowHints();
    void computeLayoutMetrics();
    void relayoutKeys();
    void updateModeForCurrentScale();
    void updateAllKeyLabelsAndVisuals();
    void updateStateSummary();
    void handleKeyPress(const QString& id);
    void handleKeyRelease(const QString& id);
    void paintKey(const QString& id, QWidget* widget);
    void logFocusState(const char* when, const QString& keyId) const;
    QString queryActiveWindowInfo() const;

    osk::backend::KeyAction makeKeyAction(const osk::layout::LayoutKey& key) const;
    void syncBackendModifierState();
    void syncLockStateFromBackend();
    void updateRetryAffordance();
    void ensureVisibleOnScreen();
    void remapOverlayToRemainingScreen();
    QScreen* overlayScreen() const;
    void clampOverlayMarginsTo(QScreen* screen);
    void watchScreen(QScreen* screen);
    void scheduleGeometrySave();
    void saveGeometryNow();
    void setStatusText(const QString& text, bool transient = false);

    int fontPixelSizeForScale(double scale) const;
    QFont fontForPixelSize(int px) const;
    bool stackedFitsAtScale(double scale) const;
    bool compactFitsAtScale(double scale, int fontPx) const;

    int lineHeightPx() const;

    bool isShiftActive() const;
    bool isCapsActive() const;

    // Assistive-technology surface: static name/description plus the checked state that
    // tracks latch/lock. Role and pressed state come from the QAbstractButton base.
    QString accessibleNameForKey(const osk::layout::LayoutKey& key) const;
    QString accessibleDescriptionForKey(const osk::layout::LayoutKey& key) const;
    void updateKeyAccessibility(const QString& id);

    // Label helpers per current visual rules
    QString mainSymbolForKey(const osk::layout::LayoutKey& key) const;      // unshifted symbol
    QString shiftedSymbolForKey(const osk::layout::LayoutKey& key) const;   // shifted symbol (or empty)
    QString compactLabelForKey(const osk::layout::LayoutKey& key) const;
    QStringList labelsForKey(const osk::layout::LayoutKey& key) const;      // 1 or 2 lines in display order

    osk::layout::LayoutModel m_model;
    osk::controller::KeyboardController m_controller;
    // Share the application's settings instance; tests or standalone use may own one.
    std::unique_ptr<osk::settings::SettingsManager> m_ownedSettings;
    osk::settings::SettingsManager* m_settings = nullptr;
    std::shared_ptr<osk::backend::InputBackend> m_backend;
    QTimer m_saveTimer;

    QWidget* m_central = nullptr;
    QWidget* m_keyArea = nullptr;
    QWidget* m_legendBar = nullptr;
    QLabel* m_statusLabel = nullptr;
    QLabel* m_stateSummaryLabel = nullptr;

    QHash<QString, KeyWidgets> m_keyWidgets;

    double m_totalKeyWidthU = 0.0;
    double m_totalKeyHeightU = 0.0;
    double m_scale = 1.0;
    double m_minScale = 1.0;
    double m_defaultScale = 1.0;
    double m_stackedThresholdScale = 1.0;
    int m_minClientW = 1;
    int m_minClientH = 1;
    int m_defaultClientW = 1;
    int m_defaultClientH = 1;
    int m_fontPx = 9;
    bool m_compactMode = false;
    bool m_platformHintsApplied = false;
    // Layer-shell role must be installed before the window is shown; Qt refuses to change the
    // shell after the xdg surface exists and margins then silently do nothing.
    bool m_layerShellPrepared = false;
    void prepareLayerShell();
    QString m_baseStatusText;
    // Drag helpers. On Wayland layer-shell the surface is positioned by margins. Once the surface
    // moves, Qt's reported global pointer position becomes unreliable, so the drag is computed from
    // the pointer's position inside the window plus the surface position we last committed.
    QPoint overlayTopLeftFromMargins() const;
    bool applyOverlayTopLeft(const QPoint& target, const char* source);
    void overlayPresent();
    void beginDrag(const QPoint& globalPos, const QPoint& windowLocal);
    void continueDrag(const QPoint& globalPos, const QPoint& windowLocal);
    void finishDrag();

    bool m_dragging = false;
    QPoint m_dragGrabLocal;       // pointer position inside the window when the drag started
    QPoint m_dragGlobalPos;       // X11/non-layer-shell delta anchor
    QPoint m_overlayCommittedTopLeft;  // screen-local surface origin currently presented
    QPoint m_overlayRequestedTopLeft;  // screen-local surface origin last requested
    bool m_overlayActive = false;
    // The output the layer role is pinned to. Kept by name because QWindow::screen() follows the
    // window geometry (which may straddle two outputs) and the QScreen object dies with the output.
    QString m_overlayScreenName;
    int m_layerMarginLeft = 40;
    int m_layerMarginBottom = 40;
    int m_overlayPresents = 0;
    int m_paints = 0;
    bool m_selfCheckMode = false;
    bool m_geometryClampInProgress = false;
};

} // namespace osk::ui
