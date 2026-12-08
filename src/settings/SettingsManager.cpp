#include "settings/SettingsManager.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QDebug>

#include <algorithm>

#ifdef Q_OS_UNIX
#include <sys/stat.h>
#endif

namespace osk::settings {

namespace {

bool restrictToOwner(const QString& path, bool directory) {
    if (path.isEmpty() || !QFileInfo::exists(path)) return true;
    QFile::Permissions perms = QFileDevice::ReadOwner | QFileDevice::WriteOwner;
    if (directory) perms |= QFileDevice::ExeOwner;
    return QFile::setPermissions(path, perms);
}

} // namespace

SettingsManager::SettingsManager(QObject* parent)
    : QObject(parent), m_settings(QStringLiteral("att-osk"), QStringLiteral("att-osk")) {
#ifdef Q_OS_UNIX
    // Anything this process creates (including QSettings' temp files) stays private. The app
    // writes only its own config, so a process-wide umask is safe here.
    ::umask(0077);
#endif
    // Create the directory before QSettings does, so it is never world-readable, even briefly.
    const QString file = m_settings.fileName();
    const QString dir = QFileInfo(file).absolutePath();
    if (!dir.isEmpty()) {
        QDir().mkpath(dir);
        if (!restrictToOwner(dir, true)) {
            qWarning("att-osk: could not restrict the config directory to the current user");
        }
    }
    if (!restrictToOwner(file, false)) {
        qWarning("att-osk: could not restrict the config file to the current user");
    }
}

void SettingsManager::syncSettings() {
    m_settings.sync();
    const QString file = m_settings.fileName();
    if (file.isEmpty()) return;
    // QSettings may create the file with permissions from the process umask; enforce and check.
    if (!restrictToOwner(QFileInfo(file).absolutePath(), true)) {
        qWarning("att-osk: could not restrict the config directory to the current user");
    }
    if (!restrictToOwner(file, false)) {
        qWarning("att-osk: could not restrict the config file to the current user");
    }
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

void SettingsManager::saveWindowGeometry(const QPoint& pos, const QSize& size) {
    m_settings.setValue("window/posX", pos.x());
    m_settings.setValue("window/posY", pos.y());
    if (size.width() > 0 && size.height() > 0) {
        m_settings.setValue("window/width", size.width());
        m_settings.setValue("window/height", size.height());
    }
    syncSettings();
}

QString SettingsManager::loadPortalRestoreToken() const {
    return m_settings.value("backend/portalRestoreToken", QString()).toString();
}

void SettingsManager::savePortalRestoreToken(const QString& token) {
    m_settings.setValue("backend/portalRestoreToken", token);
    syncSettings();
}

void SettingsManager::clearPortalRestoreToken() {
    m_settings.remove("backend/portalRestoreToken");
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
