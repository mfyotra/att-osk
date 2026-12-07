#pragma once

#include <QObject>
#include <QPoint>
#include <QSize>
#include <QSettings>
#include <QString>

namespace osk::settings {

class SettingsManager : public QObject {
    Q_OBJECT

public:
    explicit SettingsManager(QObject* parent = nullptr);

    QPoint loadWindowPosition(const QPoint& defaultPos) const;
    void saveWindowPosition(const QPoint& pos);

    QSize loadWindowSize(const QSize& defaultSize) const;
    void saveWindowSize(const QSize& size);

    // Backend mode: "auto" (default), "x11", "wayland"
    QString loadBackendMode() const;
    void saveBackendMode(const QString& mode);

    // Wayland RemoteDesktop portal restore token (best-effort persistence). Empty if none.
    QString loadPortalRestoreToken() const;
    void savePortalRestoreToken(const QString& token);

    // Overlay (Wayland layer-shell) margins for bottom-left anchored placement.
    bool hasOverlayMargins() const;
    int loadOverlayMarginLeft(int fallback) const;
    int loadOverlayMarginBottom(int fallback) const;
    void saveOverlayMargins(int left, int bottom);

private:
    // Persist and restrict the config file (and its directory) to the current user.
    void syncSettings();

    QSettings m_settings;
};

} // namespace osk::settings
