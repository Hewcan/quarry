#pragma once

#include <quarry/csv_importer.h>

#include <QFile>
#include <QObject>

#include <memory>
#include <optional>

namespace quarry {

// Private to CsvImporter. Lives on the import thread: owns the file, parses and converts the
// text of each row to the column's type. Rows that do not fit are counted here; passing the cap
// ends the run with failed().
class CsvImportWorker : public QObject
{
    Q_OBJECT

public:
    explicit CsvImportWorker(CsvImportOptions options);
    ~CsvImportWorker() override;

    void open();
    // Up to `rows` valid rows, flattened into `parameters` in mapping order (only mapped columns).
    void readBatch(int rows);
    void close();

signals:
    void opened();
    void batch(qint64 rows, qint64 skipped, QVariantList parameters, bool atEnd,
               std::vector<quarry::CsvRowError> errors);
    void failed(quarry::Error error);

private:
    qsizetype maxMappedSource() const; // highest field index the mapping reads, -1 if none
    std::optional<Error> convertRow(const QStringList &fields, QVariantList &out) const;

    CsvImportOptions m_options;
    QFile m_file;
    std::unique_ptr<CsvReader> m_reader;
    qint64 m_skippedTotal = 0;
    qint64 m_reportedErrors = 0;
    qsizetype m_fieldCount = -1; // fields every row must have
    bool m_failed = false;
};

} // namespace quarry
