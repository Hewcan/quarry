#pragma once

#include "data_file_source.h"

#include <QElapsedTimer>
#include <QObject>

#include <atomic>
#include <map>
#include <memory>

struct sqlite3;

namespace quarry {

// Does the whole import in run(), on the importer's thread, with its own SQLite connection.
class DataFileImportWorker : public QObject
{
    Q_OBJECT

public:
    DataFileImportWorker(DataImportOptions options, std::shared_ptr<std::atomic_bool> cancel);

    // Ends with exactly one of finished, failed or cancelled.
    void run();

signals:
    void progress(qint64 rowsImported);
    void finished(quarry::DataImportResult result);
    void failed(quarry::Error error);
    void cancelled();

private:
    Result<DataImportResult> import();
    Result<DataImportResult> importAll(sqlite3 *db);
    Result<DataImportedTable> importTable(sqlite3 *db, const DataImportTable &table);
    Result<DataFileSource *> source(const QString &filePath);

    DataImportOptions m_options;
    std::shared_ptr<std::atomic_bool> m_cancel;
    std::map<QString, std::unique_ptr<DataFileSource>> m_sources;
    QElapsedTimer m_progressTimer;
    qint64 m_rows = 0;
};

} // namespace quarry
