#include "data_import_worker.h"

#include <QFile>
#include <QFileInfo>

#include <new>
#include <sqlite3.h>

namespace quarry {

namespace {

constexpr int kBusyTimeoutMs = 3000;
constexpr int kProgressIntervalMs = 100;

using Database = std::unique_ptr<sqlite3, decltype(&sqlite3_close)>;
using Stmt = std::unique_ptr<sqlite3_stmt, decltype(&sqlite3_finalize)>;

Error databaseError(sqlite3 *db, int rc, const QString &context)
{
    const QString detail
        = QStringLiteral("%1 (SQLite %2: %3)")
              .arg(context)
              .arg(rc)
              .arg(QString::fromUtf8(db ? sqlite3_errmsg(db) : sqlite3_errstr(rc)));
    switch (rc & 0xff) {
    case SQLITE_BUSY:
    case SQLITE_LOCKED:
        return dataFileError(
            ErrorKind::Connection,
            DataFileText::tr("The database is in use by another process. Try again in a moment."),
            detail);
    case SQLITE_NOTADB:
    case SQLITE_CORRUPT:
        return dataFileError(
            ErrorKind::Driver,
            DataFileText::tr("The database file is damaged or is not a SQLite database."), detail);
    case SQLITE_CANTOPEN:
    case SQLITE_PERM:
    case SQLITE_READONLY:
    case SQLITE_AUTH:
        return dataFileError(ErrorKind::Permission,
                             DataFileText::tr("The database file cannot be written."), detail);
    case SQLITE_FULL:
        return dataFileError(ErrorKind::Driver, DataFileText::tr("The disk is full."), detail);
    default:
        return dataFileError(ErrorKind::Driver,
                             DataFileText::tr("The data could not be written to the database."),
                             detail);
    }
}

Result<void> exec(sqlite3 *db, const QString &sql)
{
    const int rc = sqlite3_exec(db, sql.toUtf8().constData(), nullptr, nullptr, nullptr);
    if (rc != SQLITE_OK)
        return fail(databaseError(db, rc, sql.left(200)));
    return {};
}

Result<Stmt> prepare(sqlite3 *db, const QString &sql)
{
    sqlite3_stmt *raw = nullptr;
    const QByteArray utf8 = sql.toUtf8();
    const int rc = sqlite3_prepare_v2(db, utf8.constData(), -1, &raw, nullptr);
    Stmt stmt(raw, &sqlite3_finalize);
    if (rc != SQLITE_OK)
        return Unexpected { databaseError(db, rc, sql.left(200)) };
    return stmt;
}

QString quoted(const QString &identifier)
{
    QString escaped = identifier;
    escaped.replace(u'"', QLatin1String("\"\""));
    return u'"' + escaped + u'"';
}

int bindText(sqlite3_stmt *stmt, int index, const QString &text)
{
    const QByteArray utf8 = text.toUtf8();
    return sqlite3_bind_text(stmt, index, utf8.constData(), static_cast<int>(utf8.size()),
                             SQLITE_TRANSIENT);
}

// The wanted name, or name_2, name_3... if a table, view or index already has it.
Result<QString> freeName(sqlite3 *db, const QString &wanted)
{
    QString base = wanted;
    base.remove(QChar(u'\0'));
    if (base.startsWith(u"sqlite_", Qt::CaseInsensitive))
        base.prepend(u"t_"); // reserved by SQLite
    auto stmt = prepare(db,
                        QStringLiteral("SELECT 1 FROM sqlite_schema WHERE name = ?1 COLLATE NOCASE"
                                       " AND type IN ('table', 'view', 'index')"));
    if (!stmt)
        return Unexpected { stmt.error() };
    sqlite3_stmt *raw = stmt.value().get();
    QString name = base;
    for (int n = 2;; ++n) {
        sqlite3_reset(raw);
        bindText(raw, 1, name);
        const int rc = sqlite3_step(raw);
        if (rc == SQLITE_DONE)
            return name;
        if (rc != SQLITE_ROW)
            return Unexpected { databaseError(db, rc, QStringLiteral("table name")) };
        name = QStringLiteral("%1_%2").arg(base).arg(n);
    }
}

Error cancelledError()
{
    return dataFileError(ErrorKind::Cancelled, DataFileText::tr("The operation was cancelled."));
}

} // namespace

DataFileImportWorker::DataFileImportWorker(DataImportOptions options,
                                           std::shared_ptr<std::atomic_bool> cancel)
    : m_options(std::move(options))
    , m_cancel(std::move(cancel))
{ }

void DataFileImportWorker::run()
{
    Result<DataImportResult> result = Unexpected {};
    try {
        result = import();
    } catch (const std::bad_alloc &) {
        result = Unexpected { dataFileError(
            ErrorKind::Internal, DataFileText::tr("There is not enough memory for this file.")) };
    }
    m_sources.clear();
    if (result) {
        emit progress(m_rows);
        emit finished(result.value());
    } else if (m_cancel->load()) {
        emit cancelled();
    } else {
        emit failed(result.error());
    }
}

Result<DataImportResult> DataFileImportWorker::import()
{
    if (m_cancel->load())
        return Unexpected { cancelledError() };
    const QString &path = m_options.databasePath;
    bool complete = !path.isEmpty() && !m_options.tables.empty();
    for (const DataImportTable &table : m_options.tables)
        complete = complete && !table.tableName.isEmpty();
    if (!complete)
        return Unexpected { dataFileError(
            ErrorKind::Internal,
            DataFileText::tr("The import is not configured: pick a database and a table.")) };

    // SQLite's special names (":memory:", "file:" URIs) are not files to create or to open here.
    if (path.startsWith(u':') || path.startsWith(QLatin1String("file:")))
        return Unexpected { dataFileError(
            ErrorKind::NotFound, DataFileText::tr("The database file does not exist."), path) };
    const bool create = m_options.createDatabase || !QFileInfo::exists(path);
    if (create) {
        // Exclusive creation: only a file made here may be deleted on failure.
        QFile file(path);
        if (!file.open(QIODevice::WriteOnly | QIODevice::NewOnly)) {
            const bool exists = QFileInfo::exists(path);
            return Unexpected { dataFileError(
                exists ? ErrorKind::Constraint : ErrorKind::Permission,
                exists ? DataFileText::tr("The database file already exists.")
                       : DataFileText::tr("The database file cannot be written."),
                file.errorString()) };
        }
    }

    // Removes what this import created, after the connection is closed.
    struct Cleanup
    {
        QString path;
        ~Cleanup()
        {
            if (!path.isEmpty()) {
                QFile::remove(path);
                QFile::remove(path + QLatin1String("-journal"));
            }
        }
    } cleanup { create ? path : QString() };

    sqlite3 *raw = nullptr;
    const int rc = sqlite3_open_v2(path.toUtf8().constData(), &raw, SQLITE_OPEN_READWRITE, nullptr);
    const Database db(raw, &sqlite3_close);
    if (rc != SQLITE_OK)
        return Unexpected { databaseError(db.get(), rc, QStringLiteral("open")) };
    sqlite3_busy_timeout(db.get(), kBusyTimeoutMs);

    Result<DataImportResult> result = importAll(db.get());
    if (!result) {
        // Fails when no transaction is open, which is fine.
        sqlite3_exec(db.get(), "ROLLBACK", nullptr, nullptr, nullptr);
        return result;
    }
    cleanup.path.clear();
    return result;
}

Result<DataImportResult> DataFileImportWorker::importAll(sqlite3 *db)
{
    if (const Result<void> r = exec(db, QStringLiteral("BEGIN IMMEDIATE")); !r)
        return Unexpected { r.error() };
    DataImportResult result;
    for (const DataImportTable &table : m_options.tables) {
        Result<DataImportedTable> imported = importTable(db, table);
        if (!imported)
            return Unexpected { imported.error() };
        result.tables.push_back(std::move(imported).value());
    }
    if (m_cancel->load())
        return Unexpected { cancelledError() };
    if (const Result<void> r = exec(db, QStringLiteral("COMMIT")); !r)
        return Unexpected { r.error() };
    return result;
}

Result<DataFileSource *> DataFileImportWorker::source(const QString &filePath)
{
    auto it = m_sources.find(filePath);
    if (it == m_sources.end()) {
        auto opened = DataFileSource::open(filePath, m_cancel.get());
        if (!opened)
            return Unexpected { opened.error() };
        it = m_sources.emplace(filePath, std::move(opened).value()).first;
    }
    return it->second.get();
}

Result<DataImportedTable> DataFileImportWorker::importTable(sqlite3 *db,
                                                            const DataImportTable &table)
{
    const Result<DataFileSource *> opened = source(table.filePath);
    if (!opened)
        return Unexpected { opened.error() };
    DataFileSource &file = *opened.value();

    // Pass 1: every row decides the column types.
    const Result<TableScan> scanned = scanTable(file, table.sheet, -1, false, m_cancel.get());
    if (!scanned)
        return Unexpected { scanned.error() };
    if (m_cancel->load())
        return Unexpected { cancelledError() };
    const TableScan &scan = scanned.value();
    if (!scan.hasHeader)
        return Unexpected { dataFileError(
            ErrorKind::NotFound, DataFileText::tr("The file has no data."), table.filePath) };
    const int maxColumns = sqlite3_limit(db, SQLITE_LIMIT_COLUMN, -1);
    if (scan.width > maxColumns)
        return Unexpected { dataFileError(
            ErrorKind::Unsupported,
            DataFileText::tr("A table can have at most %1 columns; this one has %2.")
                .arg(maxColumns)
                .arg(scan.width)) };

    const Result<QString> name = freeName(db, table.tableName);
    if (!name)
        return Unexpected { name.error() };
    const QStringList columns = columnNames(scan.header, scan.width);
    QStringList definitions;
    QStringList marks;
    std::vector<DataColumnType> types;
    for (int c = 0; c < scan.width; ++c) {
        const DataColumnType type = columnType(scan, c);
        types.push_back(type);
        definitions << quoted(columns.at(c))
                + (type == DataColumnType::Integer    ? QLatin1String(" INTEGER")
                       : type == DataColumnType::Real ? QLatin1String(" REAL")
                                                      : QLatin1String(" TEXT"));
        marks << QStringLiteral("?");
    }
    if (const Result<void> r = exec(db,
                                    QStringLiteral("CREATE TABLE %1 (%2)")
                                        .arg(quoted(name.value()), definitions.join(u',')));
        !r)
        return Unexpected { r.error() };
    auto prepared = prepare(
        db,
        QStringLiteral("INSERT INTO %1 VALUES (%2)").arg(quoted(name.value()), marks.join(u',')));
    if (!prepared)
        return Unexpected { prepared.error() };
    sqlite3_stmt *insert = prepared.value().get();

    // Pass 2: insert.
    DataImportedTable imported { name.value(), 0 };
    Error error;
    bool failed = false;
    bool header = true;
    const Result<void> read
        = file.readRows(table.sheet, [&](const QStringList &fields, qint64 line) {
              if (m_cancel->load())
                  return false;
              if (header) {
                  header = false;
                  return true;
              }
              // The file may have changed since pass 1.
              for (qsizetype c = scan.width; c < fields.size(); ++c) {
                  if (!fields.at(c).isEmpty()) {
                      error = extraFieldsError(line);
                      failed = true;
                      return false;
                  }
              }
              int rc = SQLITE_OK;
              for (int c = 0; c < scan.width && rc == SQLITE_OK; ++c) {
                  const QString text = c < fields.size() ? fields.at(c) : QString();
                  const DataColumnType type = types[static_cast<size_t>(c)];
                  bool ok = false;
                  if (text.isEmpty()) {
                      rc = sqlite3_bind_null(insert, c + 1);
                      continue;
                  }
                  if (type == DataColumnType::Integer) {
                      const qlonglong value = text.toLongLong(&ok);
                      if (ok) {
                          rc = sqlite3_bind_int64(insert, c + 1, value);
                          continue;
                      }
                  } else if (type == DataColumnType::Real) {
                      const double value = text.toDouble(&ok);
                      if (ok) {
                          rc = sqlite3_bind_double(insert, c + 1, value);
                          continue;
                      }
                  }
                  rc = bindText(insert, c + 1, text);
              }
              if (rc == SQLITE_OK)
                  rc = sqlite3_step(insert);
              if (rc != SQLITE_DONE) {
                  error = databaseError(db, rc, QStringLiteral("insert, line %1").arg(line));
                  failed = true;
                  return false;
              }
              sqlite3_reset(insert);
              ++imported.rows;
              ++m_rows;
              if (!m_progressTimer.isValid() || m_progressTimer.elapsed() >= kProgressIntervalMs) {
                  m_progressTimer.start();
                  emit progress(m_rows);
              }
              return true;
          });
    if (!read)
        return Unexpected { read.error() };
    if (failed)
        return Unexpected { error };
    if (m_cancel->load())
        return Unexpected { cancelledError() };
    return imported;
}

} // namespace quarry
