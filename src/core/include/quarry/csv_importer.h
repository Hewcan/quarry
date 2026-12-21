#pragma once

#include <quarry/csv_reader.h>
#include <quarry/object_path.h>
#include <quarry/provider_api.h>
#include <quarry/result.h>
#include <quarry/session.h>

#include <QElapsedTimer>
#include <QMetaType>
#include <QObject>
#include <QStringList>

#include <memory>
#include <vector>

class QThread;

namespace quarry {

class CsvImportWorker;

// One column of the table that receives data. `source` is the index of the file field that feeds
// it, or -1 to leave the column out (it gets its DEFAULT).
struct CsvColumnMapping
{
    QString target;
    ValueType type = ValueType::Text; // decides how the text is converted (ColumnDef::type)
    int source = -1;
};

struct CsvImportOptions
{
    QString filePath;
    CsvFormat format;
    ObjectPath table;
    const ISqlDialect *dialect = nullptr; // required: quoting and placeholders
    std::vector<CsvColumnMapping> mapping; // at least one column with source >= 0
    bool emptyAsNull = true; // an empty field becomes NULL (what the H5 exporter writes for NULL)
    // Rows whose text does not fit (wrong field count, bad number...) are skipped and counted.
    // More than maxErrors of them aborts and rolls back everything. 0 = the first one aborts.
    int maxErrors = 0;
};

struct CsvRowError
{
    qint64 line = 0; // 1-based line in the file where the row starts
    QString message;
};

struct CsvImportStats
{
    qint64 rowsImported = 0;
    qint64 rowsSkipped = 0;
    qint64 elapsedMs = 0;
    std::vector<CsvRowError> errors; // the first kMaxReportedErrors skipped rows
};

struct CsvPreview
{
    QStringList header; // empty when CsvFormat::header is false
    std::vector<QStringList> rows;
    int fieldCount = 0; // widest record seen
};

constexpr int kMaxReportedErrors = 100;

// Reads the first `maxRows` records for the wizard's preview. Reads at most a few KB more than
// needed, but it is still disk I/O: call it off the UI thread for network drives.
Result<CsvPreview> previewCsv(const QString &filePath, const CsvFormat &format, int maxRows = 20);

// Pairs each file header with the table column of the same name (case-insensitive); the rest are
// left unmapped. Without a header the fields map to the table columns in order.
std::vector<CsvColumnMapping> suggestCsvMapping(const QStringList &header, int fieldCount,
                                                const std::vector<ColumnDef> &tableColumns);

// Loads a CSV/TSV file into an existing table (insert mode) inside ONE transaction on a Session of
// its own: any failure, error cap or cancel rolls everything back. Lives on the UI thread; the
// file is read and converted on a worker thread, one batch at a time (the next one is parsed only
// after the previous INSERT finished), so memory is constant. Production confirmation is the
// caller's job (SqlSafety + dialog) before start().
class CsvImporter : public QObject
{
    Q_OBJECT

public:
    explicit CsvImporter(CsvImportOptions options, QObject *parent = nullptr);
    ~CsvImporter() override;

    // `session` must be open and idle; the importer owns it and closes it at the end. Not a slot:
    // moc cannot pass a unique_ptr.
    void start(std::unique_ptr<quarry::Session> session);

public slots:
    // Rolls back and ends with cancelled(). Does nothing when idle or already finished.
    void cancel();

signals:
    void progress(qint64 rowsImported); // at most every ~100 ms and at the end
    void finished(quarry::CsvImportStats stats); // committed
    void failed(quarry::Error error); // rolled back
    void cancelled(); // rolled back

private:
    enum class Phase { Idle, Begin, Insert, Commit, Rollback };

    void onStatementDone();
    void requestBatch();
    void onBatch(qint64 rows, qint64 skipped, QVariantList parameters, bool atEnd,
                 std::vector<CsvRowError> errors);
    void onSessionFailed(Error error);
    void rollback(Error error, bool cancelled);
    void conclude();
    void execute(const QString &sql, QVariantList parameters = {});
    QString insertSql(qint64 rows) const;

    CsvImportOptions m_options;
    QThread *m_thread = nullptr;
    CsvImportWorker *m_worker = nullptr; // lives on m_thread, deleted there
    std::unique_ptr<Session> m_session;
    Phase m_phase = Phase::Idle;
    CsvImportStats m_stats;
    qint64 m_pendingRows = 0; // rows in the INSERT in flight
    bool m_atEnd = false; // the worker has no more rows
    bool m_started = false;
    bool m_done = false;
    bool m_cancelRequested = false;
    bool m_endIsCancel = false;
    Error m_error;
    int m_columnCount = 0; // mapped columns
    int m_rowsPerStatement = 1;
    QElapsedTimer m_timer;
    QElapsedTimer m_progressTimer;
    qint64 m_lastProgress = -1;
};

} // namespace quarry

Q_DECLARE_METATYPE(quarry::CsvImportStats)
Q_DECLARE_METATYPE(quarry::CsvRowError)
Q_DECLARE_METATYPE(std::vector<quarry::CsvRowError>)
