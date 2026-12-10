#include "layout/KeyResolver.h"

#include <QChar>

namespace osk::layout {

namespace {

constexpr unsigned int kKeysymSpace = 0x0020;            // XK_space
constexpr unsigned int kUnicodeKeysymBase = 0x01000000; // X11 Unicode keysym range

bool isSingleLetter(const QString& text) {
    return text.size() == 1 && text.at(0).isLetter();
}

} // namespace

CharResolution resolveCharKeysym(const CharKeyInput& key, bool shiftActive, bool capsLockActive) {
    CharResolution result;

    QString base = key.symbol.isEmpty() ? key.label : key.symbol;
    if (base.isEmpty() && key.action == QStringLiteral("space")) base = QStringLiteral(" ");
    QString toType = base;

    const bool letter = isSingleLetter(key.label);
    const bool hasSecondary = !key.secondaryLabel.isEmpty();

    if (letter && !hasSecondary) {
        // Letter key: Caps affects letters only; Shift XOR Caps decides the case
        // (Shift+Caps -> lowercase). The declared symbol wins when it is a letter.
        const bool upper = (shiftActive != capsLockActive);
        QChar c = isSingleLetter(base) ? base.at(0) : key.label.at(0);
        c = upper ? c.toUpper() : c.toLower();
        toType = QString(c);
    } else if (hasSecondary) {
        // Two-symbol key: Shift selects the secondary symbol; Caps has no effect here.
        toType = shiftActive ? key.secondaryLabel : base;
        if (toType.isEmpty()) toType = base;
    } else {
        toType = base;
    }

    if (toType.isEmpty()) {
        result.unsupported = true;
        result.reason = QStringLiteral("No symbol to type for key '%1'").arg(key.keyId);
        return result;
    }

    unsigned int keysym = 0;
    if (toType == QStringLiteral(" ")) {
        keysym = kKeysymSpace;
    } else if (toType.size() == 1) {
        const uint ucs = toType.at(0).unicode();
        if (ucs >= 0x20 && ucs <= 0x7e) {
            keysym = ucs;
        } else if (ucs >= 0xa0 && ucs <= 0xff) {
            keysym = ucs;
        } else {
            keysym = kUnicodeKeysymBase | ucs;
        }
    } else {
        result.unsupported = true;
        result.reason = QStringLiteral("Multi-character symbol not supported for key '%1'").arg(key.keyId);
        return result;
    }

    result.valid = true;
    result.keysym = keysym;
    result.text = toType;
    return result;
}

} // namespace osk::layout
