#include "layout/LayoutModel.h"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>

namespace osk::layout {

namespace {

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
    model.meta.version = metaObj.value("version").toInt();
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
        if (key.w <= 0.0 || key.h <= 0.0) {
            return fail(QString("%1: key '%2' has non-positive size").arg(ctx, key.id));
        }
        if (key.x < 0.0 || key.y < 0.0) {
            return fail(QString("%1: key '%2' has negative position").arg(ctx, key.id));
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
        key.stickyEligible = ko.value("stickyEligible").toBool(false);
        key.toggleLock = ko.value("toggleLock").toBool(false);
        key.spansRows = ko.value("spansRows").toBool(false);

        model.keys.append(key);
    }

    return model;
}

} // namespace osk::layout
