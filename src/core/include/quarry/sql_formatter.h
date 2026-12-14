#pragma once

#include <QString>
#include <QStringView>

namespace quarry {

struct SqlFormatOptions
{
    int indentWidth = 4; // spaces per level
};

// Re-lays out SQL (one clause per line, one item per line in select lists, AND/OR indented,
// subqueries indented). It only changes whitespace between tokens: words, strings, quoted
// identifiers, $$ bodies and comments come out byte for byte (keyword case included), and the
// result formats to itself. Dialect-agnostic, built on SqlLexer.
QString formatSql(QStringView sql, const SqlFormatOptions &options = {});

} // namespace quarry
