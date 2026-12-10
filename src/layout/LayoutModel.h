#pragma once

#include "layout/KeyRole.h"

#include <QString>
#include <QVector>
#include <optional>

namespace osk::layout {

enum class KeyKind {
    Char,
    Modifier,
    Lock,
    Action,
    Navigation
};

struct LayoutMeta {
    QString name;
    int version = 0;
    double unitPxAt100 = 40.0;
    double keyGap = 0.10;
    double rowFuncGap = 0.25;
    double mainNavGap = 0.50;
    double navPadGap = 0.50;
    double padding = 0.40;
    double contentWidthU = 24.40;
    double contentHeightU = 6.65;
};

struct LayoutRow {
    QString id;
    double y = 0.0;
    double h = 1.0;
};

struct LayoutKey {
    QString id;
    QString label;
    QString shortLabel;      // optional compact/short form (e.g. Bksp, PrtSc)
    QString secondaryLabel;  // optional (e.g. shifted symbol)
    double x = 0.0;
    double y = 0.0;
    double w = 1.0;
    double h = 1.0;
    QString group;
    KeyKind kind = KeyKind::Action;
    KeyRole role = KeyRole::None;
    QString symbol;
    QString action;
    bool stickyEligible = false;
    bool toggleLock = false;
    bool spansRows = false;

    bool hasSecondaryLabel() const { return !secondaryLabel.isEmpty(); }
    bool isLetterKey() const;
    QString displayLabel() const { return shortLabel.isEmpty() ? label : shortLabel; }
};

struct LayoutModel {
    LayoutMeta meta;
    QVector<LayoutRow> rows;
    QVector<LayoutKey> keys;

    static std::optional<LayoutModel> loadFromFile(const QString& path, QString* errorOut = nullptr);
};

} // namespace osk::layout
