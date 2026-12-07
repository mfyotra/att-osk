#include "settings/SettingsManager.h"

#include <QFile>
#include <QFileInfo>

#include <algorithm>

namespace osk::settings {

namespace {

void restrictToOwner(const QString& path, bool directory) {
    if (path.isEmpty() || !QFileInfo::exists(path)) return;
    QFile::Permissions perms = QFileDevice::ReadOwner | QFileDevice::WriteOwner;
    if (directory) perms |= QFileDevice::ExeOwner;
    QFile::setPermissions(path, perms);
}

} // namespace

SettingsManager::SettingsManager(QObject* parent)
    : QObject(parent), m_settings(QStringLiteral("att-osk"), QStringLiteral("att-osk")) {
    // Tighten an existing config file on startup. The file can contain a portal restore
    // token, so it should not be readable by other users.
    const QString file = m_settings.fileName();
    restrictToOwner(QFileInfo(file).absolutePath(), true);
    restrictToOwner(file, false);
}

void SettingsManager::syncSettings() {
    m_settings.sync();
    const QString file = m_settings.fileName();
    if (file.isEmpty()) return;
    // QSettings creates the file with the process umask (often 0644). Restrict it and its
    // directory after every write; this is cheap and keeps the token private to the user.
    restrictToOwner(QFileInfo(file).absolutePath(), true);
    restrictToOwner(file, false);
}

QPoint SettingsManager::loadWindowPosition(const QPoint& defaultPos) const {
    if (!m_settings.contains("window/posX") || !m_settings.contains("window/posY")) {
        return defaultPos;
    }
    const int x = m_settings.value("window/posX").toInt();
    const int y = m_settings.value("window/posY").toInt();
    return QPoint(x, y);
}

void SettingsManager::saveWindowPosition(const QPoint& pos) {
    m_settings.setValue("window/posX", pos.x());
    m_settings.setValue("window/posY", pos.y());
    syncSettings();
}

QSize SettingsManager::loadWindowSize(const QSize& defaultSize) const {
    if (!m_settings.contains("window/width") || !m_settings.contains("window/height")) {
        return defaultSize;
    }
    const int w = m_settings.value("window/width").toInt();
    const int h = m_settings.value("window/height").toInt();
    if (w <= 0 || h <= 0) return defaultSize;
    return QSize(w, h);
}

void SettingsManager::saveWindowSize(const QSize& size) {
    if (size.width() <= 0 || size.height() <= 0) return;
    m_settings.setValue("window/width", size.width());
    m_settings.setValue("window/height", size.height());
    syncSettings();
}

QString SettingsManager::loadBackendMode() const {
    const QString m = m_settings.value("backend/mode", QStringLiteral("auto")).toString().toLower();
    if (m == QLatin1String("x11") || m == QLatin1String("wayland")) return m;
    return QStringLiteral("auto");
}

void SettingsManager::saveBackendMode(const QString& mode) {
    QString m = mode.toLower();
    if (m != QLatin1String("x11") && m != QLatin1String("wayland")) m = QStringLiteral("auto");
    m_settings.setValue("backend/mode", m);
    syncSettings();
}

QString SettingsManager::loadPortalRestoreToken() const {
    return m_settings.value("backend/portalRestoreToken", QString()).toString();
}

void SettingsManager::savePortalRestoreToken(const QString& token) {
    m_settings.setValue("backend/portalRestoreToken", token);
    syncSettings();
}

bool SettingsManager::hasOverlayMargins() const {
    return m_settings.contains("window/overlayMarginLeft") && m_settings.contains("window/overlayMarginBottom");
}

int SettingsManager::loadOverlayMarginLeft(int fallback) const {
    return m_settings.value("window/overlayMarginLeft", fallback).toInt();
}

int SettingsManager::loadOverlayMarginBottom(int fallback) const {
    return m_settings.value("window/overlayMarginBottom", fallback).toInt();
}

void SettingsManager::saveOverlayMargins(int left, int bottom) {
    m_settings.setValue("window/overlayMarginLeft", std::max(0, left));
    m_settings.setValue("window/overlayMarginBottom", std::max(0, bottom));
    syncSettings();
}

} // namespace osk::settings
