#pragma once

#include <QMap>
#include <QString>
#include <QVariantMap>

#include <optional>

namespace quarry::ui {

// The validated content of a layout file (docs/LAYOUTS.md). A field left out of the file is
// std::nullopt: the app then keeps its own value (the saved one, or the default of the metrics).
struct LayoutDocument
{
    std::optional<bool> sidebarVisible;
    std::optional<int> sidebarWidth;
    std::optional<bool> resultsVisible;
    std::optional<int> resultsHeight;
    std::optional<int> aiChatWidth;
    std::optional<int> recordWidth;
    std::optional<bool> showTabCloseButtons;

    std::optional<QString> themeMode; // system | light | dark | high-contrast
    std::optional<QString> density; // compact | comfortable
    std::optional<QString> animations; // system | on | off
    std::optional<double> zoom;

    // Command id -> portable shortcut; "" removes the shortcut of that command.
    QMap<QString, QString> shortcuts;

    // Only the fields that are set, under the names the QML side reads.
    QVariantMap toMap() const;
};

struct LayoutParseResult
{
    LayoutDocument document;
    int errorLine = 0; // 0 when the line is unknown or there is no error
    QString error; // empty = valid

    bool ok() const { return error.isEmpty(); }
};

// The layout the app ships with. Written to disk on request so a user has a file to start from.
QString defaultLayoutText();

// Parses and validates; the first problem found is the error, whole file rejected.
LayoutParseResult parseLayout(const QString &text);

} // namespace quarry::ui
