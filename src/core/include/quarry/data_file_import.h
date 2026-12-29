#pragma once

#include <quarry/result.h>

#include <QMetaType>
#include <QObject>
#include <QString>
#include <QStringList>

#include <atomic>
#include <cstdint>
#include <memory>
#include <vector>

class QThread;

// Opens CSV, TSV and XLSX files as tables of a SQLite database (ARCHITECTURE section 18). The
// source file is only read. The first row of a file or sheet holds the column names.
namespace quarry {

enum class DataColumnType : uint8_t { Text, Integer, Real };

struct DataFileColumn
{
    QString name; // never empty, unique within its table (case-insensitive)
    // Guessed from the preview rows only; the import decides it again reading every row.
    DataColumnType type = DataColumnType::Text;
};

// One CSV/TSV file, or one sheet of a workbook.
struct DataFileTable
{
    QString sheet; // sheet name; empty for CSV/TSV
    QString tableName; // suggested: the sheet name, or the file name without extension
    std::vector<DataFileColumn> columns;
    std::vector<QStringList> previewRows; // each as wide as `columns`
};

// True for the extensions that can be imported (.csv, .tsv, .xlsx). Does not touch the disk.
bool isDataFile(const QString &filePath);

// Blocking (disk I/O): never on the UI thread. Empty sheets are left out; a file without any table
// is an error.
Result<std::vector<DataFileTable>> inspectDataFile(const QString &filePath, int previewRows = 20);

struct DataImportTable
{
    QString filePath;
    QString sheet; // as given by inspectDataFile
    QString tableName; // wanted name; never empty
};

struct DataImportOptions
{
    QString databasePath;
    // true: the file must not exist yet. false: an existing database, or created if missing (an
    // Excel/CSV connection has no file until something is written to it).
    bool createDatabase = false;
    std::vector<DataImportTable> tables;
};

struct DataImportedTable
{
    QString tableName; // the name really used: "name_2" if "name" was taken
    qint64 rows = 0;
};

struct DataImportResult
{
    std::vector<DataImportedTable> tables; // in the order of DataImportOptions::tables
};

class DataFileImportWorker;

// Imports everything in ONE transaction on a thread of its own: on failure or cancel nothing
// remains, and a database it created is deleted. Existing tables are never changed. Lives on the
// UI thread; one import per object.
class DataFileImporter : public QObject
{
    Q_OBJECT

public:
    explicit DataFileImporter(QObject *parent = nullptr);
    ~DataFileImporter() override; // cancels and waits for the thread

    void start(DataImportOptions options);

public slots:
    void cancel(); // ends with cancelled(); does nothing when idle or finished

signals:
    void progress(qint64 rowsImported); // all tables together, at most every ~100 ms
    void finished(quarry::DataImportResult result);
    void failed(quarry::Error error);
    void cancelled();

private:
    QThread *m_thread = nullptr;
    std::shared_ptr<std::atomic_bool> m_cancel;
};

} // namespace quarry

Q_DECLARE_METATYPE(quarry::DataImportResult)
