#pragma once

#include "data_file_text.h"
#include "xlsx_reader.h"

#include <quarry/csv_reader.h>
#include <quarry/data_file_import.h>

#include <atomic>
#include <memory>
#include <vector>

namespace quarry {

// The tables of one data file: a CSV/TSV (one table, sheet "") or an XLSX workbook. Blocking.
class DataFileSource
{
public:
    static Result<std::unique_ptr<DataFileSource>> open(const QString &filePath,
                                                        const std::atomic_bool *cancel = nullptr);

    QStringList sheets() const;
    // The first row reported holds the column names.
    Result<void> readRows(const QString &sheet, const DataRowHandler &handler);
    // A CSV header fixes the width; a sheet is as wide as its widest row.
    bool fixedWidth() const { return !m_xlsx; }

private:
    DataFileSource() = default;

    QString m_filePath;
    CsvFormat m_format;
    std::unique_ptr<XlsxReader> m_xlsx;
};

// What the values of a column allow; Empty until a value is seen.
enum class ValueKind : uint8_t { Empty, Integer, Real, Text };

struct TableScan
{
    bool hasHeader = false; // false: the sheet or file is empty
    QStringList header;
    int width = 0;
    std::vector<ValueKind> kinds; // at most `width` entries
    std::vector<QStringList> preview;
};

// Reads the header and the types of the first `typeRows` rows (-1: all), keeping them when
// `keepRows`. A sheet is always read to the end to know its width.
Result<TableScan> scanTable(DataFileSource &source, const QString &sheet, int typeRows,
                            bool keepRows, const std::atomic_bool *cancel = nullptr);

DataColumnType columnType(const TableScan &scan, int column);

// Never empty and unique ignoring case.
QStringList columnNames(const QStringList &header, int width);

Error extraFieldsError(qint64 line);

} // namespace quarry
