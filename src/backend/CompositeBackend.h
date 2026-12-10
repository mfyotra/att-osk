#pragma once

#include "backend/interface/InputBackend.h"
#include "backend/PressBinding.h"

#include <QObject>
#include <memory>

namespace osk::backend::x11 { class X11Backend; }
namespace osk::backend::wayland { class PortalBackend; }

namespace osk::backend {

// Routes injection to the active backend according to the selected mode
// (auto/x11/wayland; OSK_BACKEND overrides for one run). On Wayland, auto is portal-only:
// X11 requires an explicit opt-in so the desktop portal permission stays the real gate.
// On X11, auto uses XTEST. Never injects through both for the same key.
class CompositeBackend : public QObject, public InputBackend {
    Q_OBJECT
public:
    CompositeBackend(std::shared_ptr<x11::X11Backend> x11,
                     std::shared_ptr<wayland::PortalBackend> portal,
                     QObject* parent = nullptr);
    ~CompositeBackend() override;

    BackendCapabilities probe() override;
    const BackendCapabilities& capabilities() const override { return m_caps; }

    void applyWindowHints(uintptr_t nativeWindowId) override;

    InjectionResult keyPressed(const KeyAction& key) override;
    InjectionResult keyReleased(const KeyAction& key) override;

    void setShiftActive(bool active) override;
    void setCapsLockActive(bool active) override;
    void setCtrlActive(bool active) override;
    void setAltActive(bool active) override;
    void setSuperActive(bool active) override;

    void releaseAllModifiers() override;
    void releaseAll() override;
    void shutdown() override;

    InjectionResult canProduce(const KeyAction& key) const override;

    // Forwards to the active backend; X11 reports the server state, the portal cannot.
    bool queryLockState(const QString& action, bool* active) override;

    bool canRetry() const override;
    void retry() override;

    // Start background portal authorization flow if applicable (Wayland session + mode allows).
    void startAsync();

signals:
    void backendStatusChanged(const QString& status);
    // Lock-modifier state changed outside the app (for example a physical Caps Lock press).
    void lockStatesChanged();

private slots:
    void onPortalStateChanged(const QString& stateText);

private:
    enum class Active { None, X11, Portal };

    void updateActiveAndStatus(const QString& reason = QString());
    InputBackend* activeBackend() const;
    InputBackend* activeBackendForProduce() const;
    InputBackend* x11If() const;
    bool isWaylandSession() const;
    bool modeAllowsPortal() const;
    bool modeAllowsX11() const;
    QString modeString() const;
    QString composeStatus() const;

    std::shared_ptr<x11::X11Backend> m_x11;
    std::shared_ptr<wayland::PortalBackend> m_portal;
    BackendCapabilities m_caps;
    Active m_active = Active::None;
    QString m_lastEmittedStatus;
    PressBinding m_presses;
};

} // namespace osk::backend
