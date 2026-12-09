#pragma once

#include <QString>

namespace osk::layout {

// X11 keysym for a key action name, or 0 when the action has no injectable keysym.
// Values are numeric so this platform-neutral module needs no X11 headers.
int keysymForAction(const QString& action);

// True when the action name belongs to the shared action table. Layout validation uses
// this; it also accepts a few names that have no injectable keysym.
bool isKnownAction(const QString& action);

} // namespace osk::layout
