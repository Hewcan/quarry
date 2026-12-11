#pragma once

#include <QString>
#include <QVariantMap>

namespace quarry::ui {

// What a TOML parse gives back: nested QVariantMap tables, or the first error with its line.
struct TomlResult
{
    QVariantMap table;
    int errorLine = 0; // 1-based; 0 = no error
    QString error; // plain language, translated

    bool ok() const { return errorLine == 0; }
};

// shortcut: the subset layouts need (comments, [tables], bare and quoted keys, strings, integers,
// floats, booleans and arrays of them). No dates, inline tables, array tables or dotted keys;
// they fail with a clear message. Revisit if a layout needs them.
TomlResult parseToml(const QString &text);

} // namespace quarry::ui
