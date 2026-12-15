#include "csv_import_worker.h"

#include <quarry/csv_importer.h>

#include <QCoreApplication>
#include <QFile>
#include <QLoggingCategory>
#include <QMetaObject>
#include <QThread>

Q_LOGGING_CATEGORY(lcCsvImport, "quarry.csvimport")

namespace quarry {

namespace {

constexpr int kShutdownTimeoutMs = 5000;
constexpr int kProgressIntervalMs = 100;
constexpr int kMaxRowsPerStatement = 500;
// SQLite before 3.32 allows 999 bound parameters; every engine allows at least that.
constexpr int kMaxParametersPerStatement = 900;

void registerMetaTypes()
{
    static const bool done = [] {
        qRegisterMetaType<quarry::Error>();
        qRegisterMetaType<quarry::CsvImportStats>();
        qRegisterMetaType<std::vector<quarry::CsvRowError>>();
        return true;
    }();
    Q_UNUSED(done)
}

} // namespace

Result<CsvPreview> previewCsv(const QString &filePath, const CsvFormat &format, int maxRows)
{
    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly))
        return Unexpected { Error {
            file.error() == QFileDevice::PermissionsError ? ErrorKind::Permission
                                                          : ErrorKind::NotFound,
            QCoreApplication::translate("quarry::CsvImporter", "The file cannot be opened."),
            file.errorString(),
            {},
            {} } };
    CsvReader reader(file, format);
    CsvPreview preview;
    QStringList fields;
    bool first = true;
    while (static_cast<int>(preview.rows.size()) < maxRows) {
        const Result<bool> r = reader.readRecord(fields);
        if (!r)
            return Unexpected { r.error() };
        if (!r.value())
            break;
        preview.fieldCount = qMax(preview.fieldCount, static_cast<int>(fields.size()));
        if (first && format.header)
            preview.header = fields;
        else
            preview.rows.push_back(fields);
        first = false;
    }
    return preview;
}

std::vector<CsvColumnMapping> suggestCsvMapping(const QStringList &header, int fieldCount,
                                                const std::vector<ColumnDef> &tableColumns)
{
    std::vector<CsvColumnMapping> mapping;
    mapping.reserve(tableColumns.size());
    for (size_t i = 0; i < tableColumns.size(); ++i) {
        const ColumnDef &column = tableColumns[i];
        CsvColumnMapping m { column.name, column.type, -1 };
        if (!header.isEmpty()) {
            for (int h = 0; h < header.size(); ++h) {
                if (header.at(h).trimmed().compare(column.name, Qt::CaseInsensitive) == 0) {
                    m.source = h;
                    break;
                }
            }
        } else if (static_cast<int>(i) < fieldCount) {
            m.source = static_cast<int>(i);
        }
        mapping.push_back(std::move(m));
    }
    return mapping;
}

CsvImporter::CsvImporter(CsvImportOptions options, QObject *parent)
    : QObject(parent)
    , m_options(std::move(options))
    , m_thread(new QThread) // no parent: must outlive this object if the join times out
{
    registerMetaTypes();
    for (const CsvColumnMapping &m : m_options.mapping)
        if (m.source >= 0)
            ++m_columnCount;
    if (m_columnCount > 0)
        m_rowsPerStatement
            = qBound(1, kMaxParametersPerStatement / m_columnCount, kMaxRowsPerStatement);

    m_worker = new CsvImportWorker(m_options);
    m_worker->moveToThread(m_thread);
    connect(m_thread, &QThread::finished, m_worker, &QObject::deleteLater);

    const auto q = Qt::QueuedConnection;
    connect(
        m_worker, &CsvImportWorker::opened, this,
        [this] {
            if (m_done)
                return;
            if (m_cancelRequested) {
                m_endIsCancel = true;
                conclude();
                return;
            }
            m_phase = Phase::Begin;
            execute(QStringLiteral("BEGIN"));
        },
        q);
    connect(
        m_worker, &CsvImportWorker::batch, this,
        [this](qint64 rows, qint64 skipped, QVariantList parameters, bool atEnd,
               std::vector<CsvRowError> errors) {
            onBatch(rows, skipped, std::move(parameters), atEnd, std::move(errors));
        },
        q);
    connect(
        m_worker, &CsvImportWorker::failed, this,
        [this](Error error) {
            if (m_done || m_phase == Phase::Rollback)
                return;
            if (m_phase == Phase::Idle) {
                m_error = std::move(error);
                conclude();
                return;
            }
            rollback(std::move(error), false);
        },
        q);
    m_thread->start();
}

CsvImporter::~CsvImporter()
{
    m_done = true; // no signal may come out of a dying object
    m_worker->disconnect(this);
    if (m_session) {
        m_session->disconnect(this);
        m_session->cancel();
    }
    QMetaObject::invokeMethod(m_worker, [w = m_worker] { w->close(); }, Qt::QueuedConnection);
    m_thread->quit();
    if (m_thread->wait(kShutdownTimeoutMs)) {
        delete m_thread;
    } else {
        qCWarning(lcCsvImport) << "Import thread did not stop within" << kShutdownTimeoutMs << "ms";
        connect(m_thread, &QThread::finished, m_thread, &QObject::deleteLater);
    }
}

void CsvImporter::start(std::unique_ptr<Session> session)
{
    if (m_started)
        return;
    m_started = true;
    m_session = std::move(session);
    if (!m_session || !m_options.dialect || m_columnCount == 0 || m_options.table.parts.isEmpty()) {
        m_error
            = Error { ErrorKind::Internal,
                      tr("The import is not configured: pick a table and map at least one column."),
                      {},
                      {},
                      {} };
        conclude();
        return;
    }
    connect(m_session.get(), &Session::finished, this, [this] { onStatementDone(); });
    connect(m_session.get(), &Session::failed, this,
            [this](Error e) { onSessionFailed(std::move(e)); });
    connect(m_session.get(), &Session::cancelled, this, [this] {
        if (m_done)
            return;
        if (m_phase == Phase::Rollback)
            conclude();
        else
            rollback({}, true);
    });
    m_timer.start();
    QMetaObject::invokeMethod(m_worker, [w = m_worker] { w->open(); }, Qt::QueuedConnection);
}

void CsvImporter::cancel()
{
    if (!m_started || m_done || m_cancelRequested || m_phase == Phase::Rollback)
        return;
    m_cancelRequested = true;
    if (m_session)
        m_session->cancel(); // idle session: nothing happens, the next step sees the flag
}

void CsvImporter::execute(const QString &sql, QVariantList parameters)
{
    m_session->execute(Statement { sql, std::move(parameters), 1 });
}

QString CsvImporter::insertSql(qint64 rows) const
{
    const ISqlDialect &d = *m_options.dialect;
    QStringList columns;
    for (const CsvColumnMapping &m : m_options.mapping)
        if (m.source >= 0)
            columns << d.quoteIdentifier(m.target);
    QStringList groups;
    int index = 1;
    for (qint64 r = 0; r < rows; ++r) {
        QStringList marks;
        for (int c = 0; c < m_columnCount; ++c)
            marks << d.placeholder(index++);
        groups << QLatin1Char('(') + marks.join(QLatin1Char(',')) + QLatin1Char(')');
    }
    return QStringLiteral("INSERT INTO %1 (%2) VALUES %3")
        .arg(d.qualifiedName(m_options.table), columns.join(QLatin1Char(',')),
             groups.join(QLatin1Char(',')));
}

void CsvImporter::requestBatch()
{
    QMetaObject::invokeMethod(
        m_worker, [w = m_worker, n = m_rowsPerStatement] { w->readBatch(n); },
        Qt::QueuedConnection);
}

void CsvImporter::onBatch(qint64 rows, qint64 skipped, QVariantList parameters, bool atEnd,
                          std::vector<CsvRowError> errors)
{
    if (m_done || m_phase == Phase::Rollback)
        return;
    if (m_cancelRequested) {
        rollback({}, true);
        return;
    }
    m_stats.rowsSkipped += skipped;
    for (CsvRowError &e : errors)
        if (static_cast<int>(m_stats.errors.size()) < kMaxReportedErrors)
            m_stats.errors.push_back(std::move(e));
    m_atEnd = atEnd;
    if (rows == 0) {
        m_phase = Phase::Commit;
        execute(QStringLiteral("COMMIT"));
        return;
    }
    m_pendingRows = rows;
    m_phase = Phase::Insert;
    execute(insertSql(rows), std::move(parameters));
}

void CsvImporter::onStatementDone()
{
    if (m_done)
        return;
    switch (m_phase) {
    case Phase::Begin:
        if (m_cancelRequested) {
            rollback({}, true);
            return;
        }
        m_phase = Phase::Insert;
        requestBatch();
        break;
    case Phase::Insert: {
        m_stats.rowsImported += m_pendingRows;
        m_pendingRows = 0;
        if (!m_progressTimer.isValid() || m_progressTimer.elapsed() >= kProgressIntervalMs) {
            m_progressTimer.start();
            m_lastProgress = m_stats.rowsImported;
            emit progress(m_stats.rowsImported);
        }
        if (m_cancelRequested) {
            rollback({}, true);
        } else if (m_atEnd) {
            m_phase = Phase::Commit;
            execute(QStringLiteral("COMMIT"));
        } else {
            requestBatch();
        }
        break;
    }
    case Phase::Commit:
    case Phase::Rollback:
        conclude();
        break;
    case Phase::Idle:
        break;
    }
}

void CsvImporter::onSessionFailed(Error error)
{
    if (m_done)
        return;
    switch (m_phase) {
    case Phase::Begin:
    case Phase::Idle:
        m_error = std::move(error);
        conclude(); // nothing to undo
        break;
    case Phase::Rollback:
        conclude(); // the connection drops the transaction when it closes
        break;
    default:
        rollback(std::move(error), false);
        break;
    }
}

void CsvImporter::rollback(Error error, bool cancelled)
{
    if (m_done || m_phase == Phase::Rollback)
        return;
    m_error = std::move(error);
    m_endIsCancel = cancelled;
    m_phase = Phase::Rollback;
    execute(QStringLiteral("ROLLBACK"));
}

void CsvImporter::conclude()
{
    if (m_done)
        return;
    const bool committed = m_phase == Phase::Commit && !m_endIsCancel && m_error.message.isEmpty();
    m_done = true;
    m_phase = Phase::Idle;
    if (m_session) {
        Session *session = m_session.get();
        session->disconnect(this);
        connect(session, &Session::closed, this, [this] {
            if (m_session)
                m_session.release()->deleteLater();
        });
        session->close();
    }
    QMetaObject::invokeMethod(m_worker, [w = m_worker] { w->close(); }, Qt::QueuedConnection);
    if (committed) {
        m_stats.elapsedMs = m_timer.elapsed();
        if (m_lastProgress != m_stats.rowsImported)
            emit progress(m_stats.rowsImported);
        emit finished(m_stats);
    } else if (m_endIsCancel) {
        emit cancelled();
    } else {
        emit failed(m_error);
    }
}

} // namespace quarry
