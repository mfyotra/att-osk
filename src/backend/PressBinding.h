#pragma once

#include "backend/interface/InputBackend.h"

#include <QHash>

namespace osk::backend {

// Binds each successful key press to the backend that handled it, so the matching release
// is delivered there even if the active backend changed in between. The action recorded at
// press time is reused because modifier/layout state may differ by the time the release
// arrives.
class PressBinding {
public:
    // Remember the backend and action for a successful press. A repeated press for the same
    // key id replaces the previous record.
    void record(const KeyAction& action, InputBackend* backend) {
        if (!backend) return;
        Held held;
        held.backend = backend;
        held.action = action;
        m_held.insert(action.keyId, held);
    }

    // Release the press recorded for keyId, if any. Returns false when no press was recorded;
    // callers must not invent an orphan release in that case.
    bool release(const QString& keyId, InjectionResult* result = nullptr) {
        auto it = m_held.find(keyId);
        if (it == m_held.end() || !it->backend) return false;
        const Held held = *it;
        m_held.erase(it);
        const InjectionResult released = held.backend->keyReleased(held.action);
        if (result) *result = released;
        return true;
    }

    // Release every recorded press. Used on hide, deactivate, grab loss and shutdown.
    void releaseAll() {
        const auto held = m_held;
        m_held.clear();
        for (auto it = held.constBegin(); it != held.constEnd(); ++it) {
            if (it->backend) it->backend->keyReleased(it->action);
        }
    }

    bool isEmpty() const { return m_held.isEmpty(); }

private:
    struct Held {
        InputBackend* backend = nullptr;
        KeyAction action;
    };

    QHash<QString, Held> m_held;
};

} // namespace osk::backend
