#pragma once

#include "backend/interface/InputBackend.h"

#include <QObject>
#include <QDBusInterface>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QHash>
#include <QTimer>
#include <QVariantMap>

#include <vector>

namespace osk::settings { class SettingsManager; }

namespace osk::backend::wayland {

enum class PortalState {
    Idle,
    WaitingPermission, // request in progress / prompt likely
    Authorized,
    Denied,
    Unavailable,
};

class PortalBackend : public QObject, public InputBackend {
    Q_OBJECT
public:
    explicit PortalBackend(osk::settings::SettingsManager* settings, QObject* parent = nullptr);
    ~PortalBackend() override;

    BackendCapabilities probe() override;
    const BackendCapabilities& capabilities() const override { return m_caps; }

    // Async portal session flow. Safe to call from main thread.
    void requestSession();
    bool isAuthorized() const { return m_state == PortalState::Authorized; }
    PortalState state() const { return m_state; }

    // How long a newly granted permission should last. Default is session-only (persist_mode=1);
    // pass true to request an indefinite grant (persist_mode=2) that the desktop may remember.
    void setPersistPermission(bool persist);

    bool canRetry() const override;
    void retry() override;

    // Apply platform-specific window hints if needed (default no-op).
    void applyWindowHints(uintptr_t nativeWindowId) override { (void)nativeWindowId; }

    InjectionResult keyPressed(const KeyAction& key) override;
    InjectionResult keyReleased(const KeyAction& key) override;

    void setLogicalState(const osk::layout::LogicalState& state) override { m_logical = state; }

    void releaseAllModifiers() override;
    void releaseAll() override;
    void shutdown() override;

    InjectionResult canProduce(const KeyAction& key) const override;

signals:
    void stateChanged(const QString& stateText);

private slots:
    void onRequestResponse(uint response, const QVariantMap& results);
    void onSessionClosed(const QVariantMap& details);

private:
    struct Mapping {
        bool valid = false;
        bool unsupported = false;
        int keysym = 0; // X11 keysym for NotifyKeyboardKeysym
        bool isModifierKey = false; // sticky modifier control key (no tap)
        bool isLockKey = false;
        QString reason;
    };

    void setState(PortalState s, const QString& detail = QString());
    void failSetup(const QString& detail);
    void callSetupAsync(const QString& method, const QVariantList& args, const QString& failureDetail);
    void updateCaps();
    void startCreateSession();
    void startSelectDevices();
    void startStartSession();
    bool subscribeRequestResponse(const QString& requestPath);
    void subscribeSessionClosed();
    QString requestPathFor(const QString& token) const;
    QString sessionPathFor(const QString& token) const;
    QString senderToken() const;
    QString makeToken(const char* prefix) const;

    Mapping resolveKey(const KeyAction& key) const;
    bool isStickyModifierAction(const QString& action) const;
    void rememberStickyModifierAction(const QString& action);
    bool isCapsAffectedLetter(const KeyAction& key) const;
    void applyModifierBracketForPress(const KeyAction& key);
    void applyModifierBracketForRelease(const KeyAction& key);

    InjectionResult sendKeysym(int keysym, uint state);
    void closeSession();

    osk::settings::SettingsManager* m_settings = nullptr; // not owned
    QDBusInterface* m_portal = nullptr;
    BackendCapabilities m_caps;
    PortalState m_state = PortalState::Idle;

    // Logical modifier/lock state (latched or locked) as reported by UI/controller.
    osk::layout::LogicalState m_logical;
    bool shiftActive() const {
        return osk::layout::hasModifier(m_logical.modifiers, osk::layout::ModifierMask::Shift);
    }
    bool capsLockActive() const {
        return osk::layout::hasLock(m_logical.locks, osk::layout::LockMask::CapsLock);
    }
    bool ctrlActive() const {
        return osk::layout::hasModifier(m_logical.modifiers, osk::layout::ModifierMask::Ctrl);
    }
    bool altActive() const {
        return osk::layout::hasModifier(m_logical.modifiers, osk::layout::ModifierMask::Alt);
    }
    bool superActive() const {
        return osk::layout::hasModifier(m_logical.modifiers, osk::layout::ModifierMask::Super);
    }

    // Bracketing state (per-key, as in X11 backend)
    bool m_shiftPhysDown = false;
    bool m_ctrlPhysDown = false;
    bool m_altPhysDown = false;
    bool m_superPhysDown = false;
    int m_shiftBracketKeysym = 0;
    int m_ctrlBracketKeysym = 0;
    int m_altBracketKeysym = 0;
    int m_superBracketKeysym = 0;

    // Keysyms to bracket with, updated when the user latches that modifier key. 0 means
    // the left-side default for layouts that do not provide the key.
    int m_shiftModifierKeysym = 0;
    int m_ctrlModifierKeysym = 0;
    int m_altModifierKeysym = 0;
    int m_superModifierKeysym = 0;

    // Target keysyms successfully pressed but not yet released, keyed by layout key id.
    // The release uses this mapping so later modifier/layout state cannot alter it.
    QHash<QString, int> m_heldTargetKeysyms;

    // Portal session bookkeeping
    enum class Phase { None, CreateSession, SelectDevices, Start, Done };
    Phase m_phase = Phase::None;
    QString m_subscribedRequestPath;
    bool m_sessionClosedSeen = false;
    QString m_sessionHandle;
    QString m_sessionToken;
    QString m_reqToken;
    QString m_expectedRequest;
    QString m_expectedSession;
    int m_persistModeUsed = 1; // session-only unless persist was requested
    int m_persistModeRequested = 1;
    bool m_restoreTokenWasProvided = false;
    bool m_tokenRetryUsed = false;
};

} // namespace osk::backend::wayland
