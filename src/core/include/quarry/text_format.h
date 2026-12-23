#pragma once

#include <QString>
#include <QStringList>

#include <cstdint>
#include <optional>
#include <vector>

namespace quarry {

class ISqlDialect;

// A block of cells as text, for the clipboard. A file export goes through Exporter instead.
struct TextTable
{
    // How a value is written where the format tells types apart (JSON, SQL).
    enum class Kind : uint8_t { Text, Number, Boolean, Json, Binary };

    QStringList columns;
    std::vector<Kind> kinds; // one per column
    std::vector<std::vector<std::optional<QString>>> rows; // nullopt = NULL
};

enum class TextFormat : uint8_t { Csv, Tsv, Markdown, Json, PlainText, SqlInsert, SqlInList };

// "\n" between lines and none at the end. NULL is empty in CSV, TSV, Markdown and plain text
// (an empty string is "" in CSV), null in JSON and NULL in SQL. `header` only applies to Csv and
// Tsv. SqlInsert writes one statement per row into `table` (already quoted); SqlInList takes the
// first column and leaves NULLs out. A null dialect means ANSI quoting.
QString formatText(TextFormat format, const TextTable &data, bool header = true,
                   const ISqlDialect *dialect = nullptr, const QString &table = {});

} // namespace quarry
