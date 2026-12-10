#pragma once

#include <QtGlobal>

namespace osk::debug {

// Single place for the OSK_DEBUG_* switches. Each value is read once per process, which is
// what the previous per-file static locals did.
inline bool envEnabled(const char* name) {
    return qEnvironmentVariableIntValue(name) == 1;
}

inline bool keys() {
    static const bool enabled = envEnabled("OSK_DEBUG_KEYS");
    return enabled;
}

// Backend diagnostics also follow OSK_DEBUG_KEYS so one variable shows a full key trace.
inline bool backend() {
    static const bool enabled = envEnabled("OSK_DEBUG_BACKEND") || keys();
    return enabled;
}

inline bool focus() {
    static const bool enabled = envEnabled("OSK_DEBUG_FOCUS");
    return enabled;
}

} // namespace osk::debug
