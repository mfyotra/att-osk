#include "layout/LayoutModel.h"
#include "layout/KeySymbols.h"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <cmath>
#include <algorithm>

namespace osk::layout {

namespace {

// Bounds keep every later double->int conversion inside int range and reject absurd files.
constexpr qint64 kMaxLayoutBytes = 256 * 1024;
constexpr int kMaxKeys = 512;
constexpr double kMaxCoordU = 10000.0;
// Lower bound for a key's width/height. A smaller key is unusable on screen, and because
// the window scale is a ratio of pixels to layout units, a near-zero total makes the
// computed scale (and the font size derived from it) grow without bound.
constexpr double kMinKeySizeU = 0.1;
constexpr double kMaxScale = 1000.0;

bool isFinite(double v) { return std::isfinite(v); }

bool isSingleCodePoint(const QString& s) {
    if (s.isEmpty()) return false;
    if (s.size() == 1) return !s.at(0).isSurrogate();
    return s.size() == 2 && s.at(0).isHighSurrogate() && s.at(1).isLowSurrogate();
}

bool actionAllowedForKind(KeyKind kind, const QString& action) {
    if (action.isEmpty()) return kind == KeyKind::Char;
    switch (kind) {
    case KeyKind::Char:
        return action == QLatin1String("space");
    case KeyKind::Modifier:
        return action == QLatin1String("Shift_L") || action == QLatin1String("Shift_R")
            || action == QLatin1String("Control_L") || action == QLatin1String("Control_R")
            || action == QLatin1String("Alt_L") || action == QLatin1String("Alt_R")
            || action == QLatin1String("Super_L") || action == QLatin1String("Super_R");
    case KeyKind::Lock:
        return action == QLatin1String("Caps_Lock") || action == QLatin1String("Num_Lock")
            || action == QLatin1String("Scroll_Lock");
    case KeyKind::Action:
    case KeyKind::Navigation:
        return isKnownAction(action);
    }
    return false;
}

bool parseRole(const QString& roleStr, KeyRole* role) {
    if (roleStr == QLatin1String("shift")) *role = KeyRole::Shift;
    else if (roleStr == QLatin1String("ctrl")) *role = KeyRole::Ctrl;
    else if (roleStr == QLatin1String("alt")) *role = KeyRole::Alt;
    else if (roleStr == QLatin1String("super")) *role = KeyRole::Super;
    else if (roleStr == QLatin1String("capslock")) *role = KeyRole::CapsLock;
    else if (roleStr == QLatin1String("scrolllock")) *role = KeyRole::ScrollLock;
    else if (roleStr == QLatin1String("numlock")) *role = KeyRole::NumLock;
    else return false;
    return true;
}

const char* roleName(KeyRole role) {
    switch (role) {
    case KeyRole::None: return "none";
    case KeyRole::Shift: return "shift";
    case KeyRole::Ctrl: return "ctrl";
    case KeyRole::Alt: return "alt";
    case KeyRole::Super: return "super";
    case KeyRole::CapsLock: return "capslock";
    case KeyRole::ScrollLock: return "scrolllock";
    case KeyRole::NumLock: return "numlock";
    }
    return "none";
}

// Defaults for the shipped ids. Unknown ids need an explicit "role" to take part in
// logical modifier/lock state.
KeyRole defaultRoleForId(const QString& id) {
    if (id == QLatin1String("lshift") || id == QLatin1String("rshift")) return KeyRole::Shift;
    if (id == QLatin1String("lctrl") || id == QLatin1String("rctrl")) return KeyRole::Ctrl;
    if (id == QLatin1String("lalt") || id == QLatin1String("ralt")) return KeyRole::Alt;
    if (id == QLatin1String("lwin") || id == QLatin1String("rwin")) return KeyRole::Super;
    if (id == QLatin1String("capslock")) return KeyRole::CapsLock;
    if (id == QLatin1String("scrolllock")) return KeyRole::ScrollLock;
    if (id == QLatin1String("numlock")) return KeyRole::NumLock;
    return KeyRole::None;
}

bool roleAllowedForKind(KeyRole role, KeyKind kind) {
    if (role == KeyRole::None) return true;
    if (isModifierRole(role)) return kind == KeyKind::Modifier;
    if (isLockRole(role)) return kind == KeyKind::Lock;
    return false;
}

bool roleMatchesAction(KeyRole role, const QString& action) {
    switch (role) {
    case KeyRole::None:
        return true;
    case KeyRole::Shift:
        return action == QLatin1String("Shift_L") || action == QLatin1String("Shift_R");
    case KeyRole::Ctrl:
        return action == QLatin1String("Control_L") || action == QLatin1String("Control_R");
    case KeyRole::Alt:
        return action == QLatin1String("Alt_L") || action == QLatin1String("Alt_R");
    case KeyRole::Super:
        return action == QLatin1String("Super_L") || action == QLatin1String("Super_R");
    case KeyRole::CapsLock:
        return action == QLatin1String("Caps_Lock");
    case KeyRole::ScrollLock:
        return action == QLatin1String("Scroll_Lock");
    case KeyRole::NumLock:
        return action == QLatin1String("Num_Lock");
    }
    return false;
}

bool rectanglesOverlap(const LayoutKey& a, const LayoutKey& b) {
    const double ix = std::min(a.x + a.w, b.x + b.w) - std::max(a.x, b.x);
    const double iy = std::min(a.y + a.h, b.y + b.h) - std::max(a.y, b.y);
    return ix > 1e-9 && iy > 1e-9;
}

KeyKind parseKind(const QString& kindStr, bool* ok) {
    *ok = true;
    if (kindStr == "char") return KeyKind::Char;
    if (kindStr == "modifier") return KeyKind::Modifier;
    if (kindStr == "lock") return KeyKind::Lock;
    if (kindStr == "action") return KeyKind::Action;
    if (kindStr == "navigation") return KeyKind::Navigation;
    *ok = false;
    return KeyKind::Action;
}

bool requireString(const QJsonObject& obj, const char* key, QString* out, QString* err, const QString& ctx) {
    if (!obj.contains(key) || !obj.value(key).isString()) {
        if (err) *err = QString("%1: missing or invalid string '%2'").arg(ctx, key);
        return false;
    }
    *out = obj.value(key).toString();
    return true;
}

bool requireNumber(const QJsonObject& obj, const char* key, double* out, QString* err, const QString& ctx) {
    if (!obj.contains(key) || !obj.value(key).isDouble()) {
        if (err) *err = QString("%1: missing or invalid number '%2'").arg(ctx, key);
        return false;
    }
    *out = obj.value(key).toDouble();
    return true;
}

} // namespace

bool LayoutKey::isLetterKey() const {
    if (kind != KeyKind::Char) return false;
    if (hasSecondaryLabel()) return false;
    if (label.size() != 1) return false;
    const QChar c = label.at(0);
    return c.isLetter() && c.unicode() >= 'A' && c.unicode() <= 'Z';
}

std::optional<LayoutModel> LayoutModel::loadFromFile(const QString& path, QString* errorOut) {
    auto fail = [&](const QString& msg) -> std::optional<LayoutModel> {
        if (errorOut) *errorOut = msg;
        return std::nullopt;
    };

    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        return fail(QString("Failed to open layout file: %1").arg(path));
    }
    if (file.size() > kMaxLayoutBytes) {
        return fail(QString("Layout file is too large: %1 bytes (limit %2)")
                        .arg(file.size()).arg(kMaxLayoutBytes));
    }

    const QByteArray data = file.readAll();
    QJsonParseError parseError;
    const QJsonDocument doc = QJsonDocument::fromJson(data, &parseError);
    if (parseError.error != QJsonParseError::NoError || !doc.isObject()) {
        return fail(QString("Invalid JSON in layout file '%1': %2")
                        .arg(path, parseError.errorString()));
    }

    const QJsonObject root = doc.object();
    LayoutModel model;

    // meta
    if (!root.contains("meta") || !root.value("meta").isObject()) {
        return fail("Layout: missing 'meta' object");
    }
    const QJsonObject metaObj = root.value("meta").toObject();
    if (!requireString(metaObj, "name", &model.meta.name, errorOut, "meta")) return std::nullopt;
    if (!metaObj.contains("version") || !metaObj.value("version").isDouble()) {
        return fail("meta: missing or invalid 'version'");
    }
    const double versionValue = metaObj.value("version").toDouble();
    if (!isFinite(versionValue) || versionValue < 0 || versionValue > 100
        || std::floor(versionValue) != versionValue) {
        return fail("meta: 'version' out of range");
    }
    model.meta.version = static_cast<int>(versionValue);
    if (!requireNumber(metaObj, "unitPxAt100", &model.meta.unitPxAt100, errorOut, "meta")) return std::nullopt;
    if (!requireNumber(metaObj, "padding", &model.meta.padding, errorOut, "meta")) return std::nullopt;

    if (!metaObj.contains("gaps") || !metaObj.value("gaps").isObject()) {
        return fail("meta: missing 'gaps' object");
    }
    const QJsonObject gaps = metaObj.value("gaps").toObject();
    if (!requireNumber(gaps, "key", &model.meta.keyGap, errorOut, "meta.gaps")) return std::nullopt;
    if (!requireNumber(gaps, "rowFuncGap", &model.meta.rowFuncGap, errorOut, "meta.gaps")) return std::nullopt;
    if (!requireNumber(gaps, "mainNav", &model.meta.mainNavGap, errorOut, "meta.gaps")) return std::nullopt;
    // navPad is optional in newer layouts (e.g. TKL without numpad)
    if (gaps.contains("navPad")) {
        if (!gaps.value("navPad").isDouble()) return fail("meta.gaps: invalid 'navPad'");
        model.meta.navPadGap = gaps.value("navPad").toDouble();
    } else {
        model.meta.navPadGap = 0.0;
    }

    if (!metaObj.contains("contentSizeU") || !metaObj.value("contentSizeU").isObject()) {
        return fail("meta: missing 'contentSizeU' object");
    }
    const QJsonObject content = metaObj.value("contentSizeU").toObject();
    if (!requireNumber(content, "w", &model.meta.contentWidthU, errorOut, "meta.contentSizeU")) return std::nullopt;
    if (!requireNumber(content, "h", &model.meta.contentHeightU, errorOut, "meta.contentSizeU")) return std::nullopt;

    if (model.meta.unitPxAt100 <= 0 || model.meta.contentWidthU <= 0 || model.meta.contentHeightU <= 0) {
        return fail("meta: unitPxAt100 and contentSizeU must be positive");
    }
    if (!isFinite(model.meta.unitPxAt100) || model.meta.unitPxAt100 > kMaxScale
        || !isFinite(model.meta.padding) || model.meta.padding < 0 || model.meta.padding > kMaxScale
        || !isFinite(model.meta.contentWidthU) || model.meta.contentWidthU > kMaxCoordU
        || !isFinite(model.meta.contentHeightU) || model.meta.contentHeightU > kMaxCoordU
        || !isFinite(model.meta.keyGap) || model.meta.keyGap < 0 || model.meta.keyGap > kMaxScale
        || !isFinite(model.meta.rowFuncGap) || model.meta.rowFuncGap < 0
        || model.meta.rowFuncGap > kMaxScale
        || !isFinite(model.meta.mainNavGap) || model.meta.mainNavGap < 0
        || model.meta.mainNavGap > kMaxScale
        || !isFinite(model.meta.navPadGap) || model.meta.navPadGap < 0
        || model.meta.navPadGap > kMaxScale) {
        return fail("meta: values out of range or not finite");
    }

    // rows (optional but validated if present)
    if (root.contains("rows")) {
        if (!root.value("rows").isArray()) return fail("Layout: 'rows' must be an array");
        const QJsonArray rowsArr = root.value("rows").toArray();
        QSet<QString> rowIds;
        for (const QJsonValue& rv : rowsArr) {
            if (!rv.isObject()) return fail("rows: each row must be an object");
            const QJsonObject ro = rv.toObject();
            LayoutRow row;
            if (!requireString(ro, "id", &row.id, errorOut, "rows")) return std::nullopt;
            if (!requireNumber(ro, "y", &row.y, errorOut, "rows")) return std::nullopt;
            if (!requireNumber(ro, "h", &row.h, errorOut, "rows")) return std::nullopt;
            if (!isFinite(row.y) || row.y < 0 || row.y > kMaxCoordU
                || !isFinite(row.h) || row.h <= 0 || row.h > kMaxCoordU) {
                return fail(QString("rows: row '%1' geometry out of range").arg(row.id));
            }
            if (rowIds.contains(row.id)) return fail(QString("rows: duplicate id '%1'").arg(row.id));
            rowIds.insert(row.id);
            model.rows.append(row);
        }
    }

    // keys
    if (!root.contains("keys") || !root.value("keys").isArray()) {
        return fail("Layout: missing 'keys' array");
    }
    const QJsonArray keysArr = root.value("keys").toArray();
    if (keysArr.isEmpty()) {
        return fail("Layout: 'keys' array must not be empty");
    }
    if (keysArr.size() > kMaxKeys) {
        return fail(QString("Layout: too many keys (%1, limit %2)").arg(keysArr.size()).arg(kMaxKeys));
    }

    QSet<QString> keyIds;
    const QSet<QString> validGroups = {"function", "main", "nav", "numpad"};

    for (int i = 0; i < keysArr.size(); ++i) {
        if (!keysArr.at(i).isObject()) {
            return fail(QString("keys[%1]: must be an object").arg(i));
        }
        const QJsonObject ko = keysArr.at(i).toObject();
        const QString ctx = QString("keys[%1]").arg(i);

        LayoutKey key;
        if (!requireString(ko, "id", &key.id, errorOut, ctx)) return std::nullopt;
        if (!requireString(ko, "label", &key.label, errorOut, ctx)) return std::nullopt;
        if (!requireNumber(ko, "x", &key.x, errorOut, ctx)) return std::nullopt;
        if (!requireNumber(ko, "y", &key.y, errorOut, ctx)) return std::nullopt;
        if (!requireNumber(ko, "w", &key.w, errorOut, ctx)) return std::nullopt;
        if (!requireNumber(ko, "h", &key.h, errorOut, ctx)) return std::nullopt;
        if (!requireString(ko, "group", &key.group, errorOut, ctx)) return std::nullopt;

        QString kindStr;
        if (!requireString(ko, "kind", &kindStr, errorOut, ctx)) return std::nullopt;
        bool kindOk = false;
        key.kind = parseKind(kindStr, &kindOk);
        if (!kindOk) return fail(QString("%1: invalid kind '%2'").arg(ctx, kindStr));

        if (keyIds.contains(key.id)) {
            return fail(QString("%1: duplicate key id '%2'").arg(ctx, key.id));
        }
        keyIds.insert(key.id);

        if (!validGroups.contains(key.group)) {
            return fail(QString("%1: invalid group '%2'").arg(ctx, key.group));
        }
        if (!isFinite(key.x) || !isFinite(key.y) || !isFinite(key.w) || !isFinite(key.h)) {
            return fail(QString("%1: key '%2' has a non-finite geometry").arg(ctx, key.id));
        }
        if (key.w < kMinKeySizeU || key.h < kMinKeySizeU || key.w > kMaxCoordU || key.h > kMaxCoordU) {
            return fail(QString("%1: key '%2' size out of range").arg(ctx, key.id));
        }
        if (key.x < 0.0 || key.y < 0.0 || key.x > kMaxCoordU || key.y > kMaxCoordU) {
            return fail(QString("%1: key '%2' position out of range").arg(ctx, key.id));
        }

        if (ko.contains("shortLabel") && ko.value("shortLabel").isString()) {
            key.shortLabel = ko.value("shortLabel").toString();
        }
        if (ko.contains("secondaryLabel") && ko.value("secondaryLabel").isString()) {
            key.secondaryLabel = ko.value("secondaryLabel").toString();
        } else if (ko.contains("shiftLabel") && ko.value("shiftLabel").isString()) {
            // backward compatibility
            key.secondaryLabel = ko.value("shiftLabel").toString();
        }
        if (ko.contains("symbol") && ko.value("symbol").isString()) {
            key.symbol = ko.value("symbol").toString();
        }
        if (ko.contains("action") && ko.value("action").isString()) {
            key.action = ko.value("action").toString();
        }
        if (!key.symbol.isEmpty() && !isSingleCodePoint(key.symbol)) {
            return fail(QString("%1: key '%2' symbol must be one code point").arg(ctx, key.id));
        }
        if (!actionAllowedForKind(key.kind, key.action)) {
            return fail(QString("%1: action '%2' is not valid for kind '%3'")
                            .arg(ctx, key.action, kindStr));
        }

        if (ko.contains("role")) {
            if (!ko.value("role").isString()) {
                return fail(QString("%1: key '%2' role must be a string").arg(ctx, key.id));
            }
            const QString roleStr = ko.value("role").toString();
            if (!parseRole(roleStr, &key.role)) {
                return fail(QString("%1: key '%2' has invalid role '%3'").arg(ctx, key.id, roleStr));
            }
        } else {
            // Backward compatible defaults for the shipped ids; unknown ids stay None.
            key.role = defaultRoleForId(key.id);
        }
        if (!roleAllowedForKind(key.role, key.kind)) {
            return fail(QString("%1: key '%2' role '%3' is not valid for kind '%4'")
                            .arg(ctx, key.id, QLatin1String(roleName(key.role)), kindStr));
        }
        if (!roleMatchesAction(key.role, key.action)) {
            return fail(QString("%1: key '%2' role '%3' does not match action '%4'")
                            .arg(ctx, key.id, QLatin1String(roleName(key.role)), key.action));
        }

        key.stickyEligible = ko.value("stickyEligible").toBool(false);
        key.toggleLock = ko.value("toggleLock").toBool(false);
        key.spansRows = ko.value("spansRows").toBool(false);

        model.keys.append(key);
    }

    // Overlapping key rectangles make hit-testing ambiguous; reject them.
    for (qsizetype i = 0; i < model.keys.size(); ++i) {
        for (qsizetype j = i + 1; j < model.keys.size(); ++j) {
            if (rectanglesOverlap(model.keys.at(i), model.keys.at(j))) {
                return fail(QString("Layout: keys '%1' and '%2' overlap")
                                .arg(model.keys.at(i).id, model.keys.at(j).id));
            }
        }
    }

    return model;
}

} // namespace osk::layout
