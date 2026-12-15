#include <quarry/csv_importer.h>
#include <quarry/csv_reader.h>
#include <quarry/exporter.h>
#include <quarry/provider_registry.h>

#include <QBuffer>
#include <QElapsedTimer>
#include <QFile>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

#include <sqlite3.h>

using namespace quarry;

namespace {

QStringList readAllRecords(const QByteArray &bytes, const CsvFormat &format,
                           QString *error = nullptr)
{
    QByteArray copy = bytes;
    QBuffer buffer(&copy);
    buffer.open(QIODevice::ReadOnly);
    CsvReader reader(buffer, format);
    QStringList out;
    QStringList fields;
    for (;;) {
        const Result<bool> r = reader.readRecord(fields);
        if (!r) {
            if (error)
                *error = r.error().message;
            break;
        }
        if (!r.value())
            break;
        out << fields.join(QStringLiteral("|"));
    }
    return out;
}

// A throwaway SQLite database file, queried through the C API (independent of the code under test).
class Db
{
public:
    explicit Db(const QString &path) { sqlite3_open(path.toUtf8().constData(), &m_db); }
    ~Db() { sqlite3_close(m_db); }

    void exec(const char *sql)
    {
        char *err = nullptr;
        if (sqlite3_exec(m_db, sql, nullptr, nullptr, &err) != SQLITE_OK) {
            qWarning() << "sqlite:" << err << sql;
            sqlite3_free(err);
        }
    }

    QString scalar(const char *sql)
    {
        sqlite3_stmt *stmt = nullptr;
        QString out;
        if (sqlite3_prepare_v2(m_db, sql, -1, &stmt, nullptr) == SQLITE_OK
            && sqlite3_step(stmt) == SQLITE_ROW) {
            const unsigned char *text = sqlite3_column_text(stmt, 0);
            out = text ? QString::fromUtf8(reinterpret_cast<const char *>(text))
                       : QStringLiteral("<null>");
        }
        sqlite3_finalize(stmt);
        return out;
    }

private:
    sqlite3 *m_db = nullptr;
};

} // namespace

class TstCsvImport : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();

    void readerQuotesAndLineEnds();
    void readerBlankLinesAndEof();
    void readerEncodings();
    void readerUnterminatedQuote();
    void readerInvalidUtf8();
    void readerAcrossChunks();
    void previewAndMapping();
    void importBasic();
    void importMappingSubsetAndDefaults();
    void importSkipsBadRowsUpToCap();
    void importAbortsAndRollsBack();
    void importDatabaseErrorRollsBack();
    void importBoolAndBase64();
    void importEmptyHandling();
    void importNoHeaderTruncatedFirstRow();
    void importReportsAtMostKMaxErrors();
    void readerUtf16BigEndianAndTruncation();
    void importMissingFile();
    void importCancelRollsBack();
    void importManyRows();
    void roundTripWithExporter();

private:
    QString dbPath(const QString &name) const { return m_dir.filePath(name); }
    QString writeFile(const QString &name, const QByteArray &bytes)
    {
        const QString path = m_dir.filePath(name);
        QFile f(path);
        if (!f.open(QIODevice::WriteOnly))
            qWarning() << "cannot write" << path;
        f.write(bytes);
        return path;
    }
    ConnectionProfile profile(const QString &db) const
    {
        ConnectionProfile p;
        p.id = QUuid::createUuid();
        p.name = QStringLiteral("test");
        p.providerId = QStringLiteral("sqlite");
        p.values = { { QStringLiteral("file"), db } };
        return p;
    }
    std::unique_ptr<Session> openSession(const QString &db)
    {
        auto connection = m_registry.createConnection(profile(db), {});
        if (!connection)
            return nullptr;
        auto session = std::make_unique<Session>(std::move(connection).value());
        QSignalSpy opened(session.get(), &Session::opened);
        session->open();
        if (!opened.wait(15000))
            return nullptr;
        return session;
    }
    CsvImportOptions options(const QString &file, std::vector<CsvColumnMapping> mapping,
                             const QString &table = QStringLiteral("t")) const
    {
        CsvImportOptions o;
        o.filePath = file;
        o.table = ObjectPath { { table }, ObjectKind::Table };
        o.dialect = m_dialect;
        o.mapping = std::move(mapping);
        return o;
    }
    static std::vector<CsvColumnMapping> abcMapping()
    {
        return { { QStringLiteral("id"), ValueType::Int64, 0 },
                 { QStringLiteral("name"), ValueType::Text, 1 },
                 { QStringLiteral("score"), ValueType::Double, 2 } };
    }

    // Runs one import and waits for its single outcome: "finished", "failed" or "cancelled".
    QString runImport(const CsvImportOptions &o, const QString &db, CsvImportStats *stats = nullptr,
                      Error *error = nullptr)
    {
        auto session = openSession(db);
        if (!session)
            return QStringLiteral("no session");
        CsvImporter importer(o);
        QSignalSpy finished(&importer, &CsvImporter::finished);
        QSignalSpy failed(&importer, &CsvImporter::failed);
        QSignalSpy cancelled(&importer, &CsvImporter::cancelled);
        importer.start(std::move(session));
        QElapsedTimer timer;
        timer.start();
        while (finished.count() + failed.count() + cancelled.count() == 0
               && timer.elapsed() < 60000)
            QTest::qWait(10);
        if (finished.count() == 1) {
            if (stats)
                *stats = finished.at(0).at(0).value<CsvImportStats>();
            return QStringLiteral("finished");
        }
        if (failed.count() == 1) {
            if (error)
                *error = failed.at(0).at(0).value<Error>();
            return QStringLiteral("failed");
        }
        return cancelled.count() == 1 ? QStringLiteral("cancelled") : QStringLiteral("timeout");
    }

    ProviderRegistry m_registry;
    QTemporaryDir m_dir;
    const ISqlDialect *m_dialect = nullptr;
};

void TstCsvImport::initTestCase()
{
    QVERIFY(m_dir.isValid());
    m_registry.scan(QStringLiteral(QUARRY_PLUGIN_DIR));
    QString error;
    IDatabaseProvider *provider = m_registry.provider(QStringLiteral("sqlite"), &error);
    QVERIFY2(provider, qPrintable(error));
    m_dialect = &provider->dialect();
}

void TstCsvImport::readerQuotesAndLineEnds()
{
    CsvFormat f;
    const QByteArray text = "a,\"b,1\",\"say \"\"hi\"\"\"\r\n\"multi\nline\",,x\rlast,\"\",y\n";
    const QStringList got = readAllRecords(text, f);
    QCOMPARE(got.size(), 3);
    QCOMPARE(got.at(0), QStringLiteral("a|b,1|say \"hi\""));
    QCOMPARE(got.at(1), QStringLiteral("multi\nline||x"));
    QCOMPARE(got.at(2), QStringLiteral("last||y"));

    f.delimiter = QLatin1Char('\t');
    QCOMPARE(readAllRecords("a\tb,c\t\"d\te\"\n", f), QStringList { QStringLiteral("a|b,c|d\te") });
}

void TstCsvImport::readerBlankLinesAndEof()
{
    CsvFormat f;
    QCOMPARE(readAllRecords("\n\na,b\n\r\n\nc,d", f),
             (QStringList { QStringLiteral("a|b"), QStringLiteral("c|d") }));
    QCOMPARE(readAllRecords("", f), QStringList());
    QCOMPARE(readAllRecords("x,", f), QStringList { QStringLiteral("x|") });
}

void TstCsvImport::readerEncodings()
{
    CsvFormat f;
    const QString text = QStringLiteral(u"ñ,日本\n");
    // UTF-8 with BOM, detected.
    QCOMPARE(readAllRecords("\xEF\xBB\xBF" + text.toUtf8(), f),
             QStringList { QStringLiteral(u"ñ|日本") });
    // UTF-16 LE with BOM, detected.
    QByteArray le("\xFF\xFE", 2);
    le.append(reinterpret_cast<const char *>(text.utf16()), text.size() * 2);
    QCOMPARE(readAllRecords(le, f), QStringList { QStringLiteral(u"ñ|日本") });
    // Latin-1 only when asked for.
    f.encoding = CsvEncoding::Latin1;
    QCOMPARE(readAllRecords("caf\xE9,x\n", f), QStringList { QStringLiteral(u"café|x") });
}

void TstCsvImport::readerUnterminatedQuote()
{
    QString error;
    readAllRecords("a,b\n\"never closed,1\n", CsvFormat {}, &error);
    QVERIFY(!error.isEmpty());
}

void TstCsvImport::readerInvalidUtf8()
{
    QString error;
    readAllRecords("a,\xFF\xFE\xFD\n", CsvFormat {}, &error);
    QVERIFY(!error.isEmpty());
}

void TstCsvImport::readerAcrossChunks()
{
    // Bigger than the 64 KB read chunk, with multi-byte characters and quoted line breaks, so
    // chunk boundaries land inside values (and inside UTF-8 sequences).
    QByteArray text;
    for (int i = 0; i < 6000; ++i)
        text += QByteArray::number(i) + ",\"línea\nñ " + QByteArray::number(i) + "\",日本\n";
    const QStringList got = readAllRecords(text, CsvFormat {});
    QCOMPARE(got.size(), 6000);
    QCOMPARE(got.at(5999), QStringLiteral(u"5999|línea\nñ 5999|日本"));
}

void TstCsvImport::previewAndMapping()
{
    const QString path = writeFile(QStringLiteral("p.csv"), "ID,Name,extra\n1,a,x\n2,b,y\n3,c,z\n");
    const Result<CsvPreview> p = previewCsv(path, CsvFormat {}, 2);
    QVERIFY(p);
    QCOMPARE(p.value().header, (QStringList { "ID", "Name", "extra" }));
    QCOMPARE(p.value().rows.size(), size_t(2));
    QCOMPARE(p.value().fieldCount, 3);

    std::vector<ColumnDef> columns(3);
    columns[0].name = QStringLiteral("id");
    columns[0].type = ValueType::Int64;
    columns[1].name = QStringLiteral("name");
    columns[2].name = QStringLiteral("other");
    const auto m = suggestCsvMapping(p.value().header, p.value().fieldCount, columns);
    QCOMPARE(m.size(), size_t(3));
    QCOMPARE(m[0].source, 0);
    QCOMPARE(m[1].source, 1);
    QCOMPARE(m[2].source, -1);

    const auto positional = suggestCsvMapping({}, 2, columns);
    QCOMPARE(positional[1].source, 1);
    QCOMPARE(positional[2].source, -1);

    QVERIFY(!previewCsv(m_dir.filePath(QStringLiteral("nope.csv")), CsvFormat {}));
}

void TstCsvImport::importBasic()
{
    const QString db = dbPath(QStringLiteral("basic.db"));
    {
        Db d(db);
        d.exec("CREATE TABLE t(id INTEGER, name TEXT, score REAL)");
    }
    const QString file
        = writeFile(QStringLiteral("basic.csv"),
                    "id,name,score\n1,plain,1.5\n2,\"has,comma\",\n3,\"ñ\nx\",-0.25\n");
    CsvImportStats stats;
    QCOMPARE(runImport(options(file, abcMapping()), db, &stats), QStringLiteral("finished"));
    QCOMPARE(stats.rowsImported, 3);
    QCOMPARE(stats.rowsSkipped, 0);
    Db d(db);
    QCOMPARE(d.scalar("SELECT count(*) FROM t"), QStringLiteral("3"));
    QCOMPARE(d.scalar("SELECT name FROM t WHERE id = 2"), QStringLiteral("has,comma"));
    QCOMPARE(d.scalar("SELECT score FROM t WHERE id = 2"), QStringLiteral("<null>"));
    QCOMPARE(d.scalar("SELECT name FROM t WHERE id = 3"), QStringLiteral(u"ñ\nx"));
    QCOMPARE(d.scalar("SELECT typeof(score) FROM t WHERE id = 1"), QStringLiteral("real"));
}

void TstCsvImport::importMappingSubsetAndDefaults()
{
    const QString db = dbPath(QStringLiteral("subset.db"));
    {
        Db d(db);
        d.exec("CREATE TABLE t(id INTEGER, name TEXT, note TEXT DEFAULT 'dflt')");
    }
    // Columns swapped in the file; "note" stays unmapped and keeps its default.
    const QString file = writeFile(QStringLiteral("subset.csv"), "n,i\nuno,1\ndos,2\n");
    CsvImportOptions o = options(file,
                                 { { "id", ValueType::Int64, 1 },
                                   { "name", ValueType::Text, 0 },
                                   { "note", ValueType::Text, -1 } });
    QCOMPARE(runImport(o, db), QStringLiteral("finished"));
    Db d(db);
    QCOMPARE(d.scalar("SELECT name || '/' || note FROM t WHERE id = 2"),
             QStringLiteral("dos/dflt"));

    // No header: fields map by position.
    const QString raw = writeFile(QStringLiteral("raw.csv"), "7,siete\n");
    CsvImportOptions r
        = options(raw, { { "id", ValueType::Int64, 0 }, { "name", ValueType::Text, 1 } });
    r.format.header = false;
    QCOMPARE(runImport(r, db), QStringLiteral("finished"));
    QCOMPARE(d.scalar("SELECT name FROM t WHERE id = 7"), QStringLiteral("siete"));
}

void TstCsvImport::importSkipsBadRowsUpToCap()
{
    const QString db = dbPath(QStringLiteral("skip.db"));
    {
        Db d(db);
        d.exec("CREATE TABLE t(id INTEGER, name TEXT, score REAL)");
    }
    const QString file
        = writeFile(QStringLiteral("skip.csv"),
                    "id,name,score\n1,a,1\nx,b,2\n3,c\n4,d,4\n5,e,notanumber\n6,f,6\n");
    CsvImportOptions o = options(file, abcMapping());
    o.maxErrors = 3;
    CsvImportStats stats;
    QCOMPARE(runImport(o, db, &stats), QStringLiteral("finished"));
    QCOMPARE(stats.rowsImported, 3);
    QCOMPARE(stats.rowsSkipped, 3);
    QCOMPARE(stats.errors.size(), size_t(3));
    QCOMPARE(stats.errors[0].line, 3); // header is line 1
    QCOMPARE(stats.errors[1].line, 4);
    Db d(db);
    QCOMPARE(d.scalar("SELECT group_concat(id) FROM t"), QStringLiteral("1,4,6"));
}

void TstCsvImport::importAbortsAndRollsBack()
{
    const QString db = dbPath(QStringLiteral("abort.db"));
    {
        Db d(db);
        d.exec("CREATE TABLE t(id INTEGER, name TEXT, score REAL)");
    }
    // The bad row comes after good rows that were already inserted: they must disappear.
    // 700 good rows span three INSERT statements (300 rows each) before the bad one is reached.
    QByteArray text = "id,name,score\n";
    for (int i = 0; i < 700; ++i)
        text += QByteArray::number(i) + ",n,1\n";
    text += "zz,c,3\n";
    const QString file = writeFile(QStringLiteral("abort.csv"), text);
    CsvImportOptions o = options(file, abcMapping());
    o.maxErrors = 0;
    Error error;
    QCOMPARE(runImport(o, db, nullptr, &error), QStringLiteral("failed"));
    QVERIFY(error.message.contains(QStringLiteral("line 702")));
    Db d(db);
    QCOMPARE(d.scalar("SELECT count(*) FROM t"), QStringLiteral("0"));
}

void TstCsvImport::importDatabaseErrorRollsBack()
{
    const QString db = dbPath(QStringLiteral("dberr.db"));
    {
        Db d(db);
        d.exec("CREATE TABLE t(id INTEGER PRIMARY KEY, name TEXT, score REAL)");
        d.exec("INSERT INTO t VALUES (650, 'existing', 0)");
    }
    // The duplicate is in the third statement: the first two were already inserted.
    QByteArray text = "id,name,score\n";
    for (int i = 0; i < 700; ++i)
        text += QByteArray::number(i) + ",n,1\n";
    const QString file = writeFile(QStringLiteral("dberr.csv"), text);
    CsvImportOptions o = options(file, abcMapping());
    Error error;
    QCOMPARE(runImport(o, db, nullptr, &error), QStringLiteral("failed"));
    QCOMPARE(error.kind, ErrorKind::Constraint);
    Db d(db);
    QCOMPARE(d.scalar("SELECT count(*) FROM t"), QStringLiteral("1"));
}

void TstCsvImport::importBoolAndBase64()
{
    const QString db = dbPath(QStringLiteral("bool.db"));
    {
        Db d(db);
        d.exec("CREATE TABLE t(id INTEGER, flag INTEGER, blob BLOB)");
    }
    const std::vector<CsvColumnMapping> mapping = { { "id", ValueType::Int64, 0 },
                                                    { "flag", ValueType::Bool, 1 },
                                                    { "blob", ValueType::Bytes, 2 } };
    const QString good
        = writeFile(QStringLiteral("bool.csv"), "id,flag,blob\n1,true,AP9h\n2,F,\n3,yes,aGk=\n");
    QCOMPARE(runImport(options(good, mapping), db), QStringLiteral("finished"));
    Db d(db);
    QCOMPARE(d.scalar("SELECT group_concat(flag) FROM t ORDER BY id"), QStringLiteral("1,0,1"));
    QCOMPARE(d.scalar("SELECT hex(blob) FROM t WHERE id = 1"), QStringLiteral("00FF61"));

    // Bad boolean, bad base64 and non-Latin-1 text in a base64 column all reject the row.
    const QString bad
        = writeFile(QStringLiteral("bool_bad.csv"),
                    "id,flag,blob\n10,maybe,AP9h\n11,true,!!notbase64\n12,true,日本\n");
    CsvImportOptions o = options(bad, mapping);
    o.maxErrors = 10;
    CsvImportStats stats;
    QCOMPARE(runImport(o, db, &stats), QStringLiteral("finished"));
    QCOMPARE(stats.rowsImported, 0);
    QCOMPARE(stats.rowsSkipped, 3);
    QCOMPARE(d.scalar("SELECT count(*) FROM t WHERE id >= 10"), QStringLiteral("0"));
}

void TstCsvImport::importEmptyHandling()
{
    const QString db = dbPath(QStringLiteral("empty.db"));
    {
        Db d(db);
        d.exec("CREATE TABLE t(id INTEGER, name TEXT, score REAL)");
    }
    const QString file = writeFile(QStringLiteral("empty.csv"), "id,name,score\n1,,\n");
    CsvImportOptions o = options(file, abcMapping());
    o.emptyAsNull = false;
    QCOMPARE(runImport(o, db), QStringLiteral("finished"));
    Db d(db);
    // Text keeps the empty string; a number has no empty form, so it is still NULL.
    QCOMPARE(d.scalar("SELECT typeof(name) || typeof(score) FROM t"), QStringLiteral("textnull"));
    QCOMPARE(d.scalar("SELECT length(name) FROM t"), QStringLiteral("0"));
}

void TstCsvImport::importNoHeaderTruncatedFirstRow()
{
    const QString db = dbPath(QStringLiteral("nohdr.db"));
    {
        Db d(db);
        d.exec("CREATE TABLE t(id INTEGER, name TEXT, score REAL)");
    }
    const QString file = writeFile(QStringLiteral("nohdr.csv"), "1\n2,b,2\n3,c,3\n");
    CsvImportOptions o = options(file, abcMapping());
    o.format.header = false;
    o.maxErrors = 1;
    CsvImportStats stats;
    QCOMPARE(runImport(o, db, &stats), QStringLiteral("finished"));
    QCOMPARE(stats.rowsImported, 2);
    QCOMPARE(stats.rowsSkipped, 1);
}

void TstCsvImport::importReportsAtMostKMaxErrors()
{
    const QString db = dbPath(QStringLiteral("many_err.db"));
    {
        Db d(db);
        d.exec("CREATE TABLE t(id INTEGER, name TEXT, score REAL)");
    }
    QByteArray text = "id,name,score\n";
    for (int i = 0; i < kMaxReportedErrors + 50; ++i)
        text += "x,n,1\n";
    text += "1,ok,1\n";
    const QString file = writeFile(QStringLiteral("many_err.csv"), text);
    CsvImportOptions o = options(file, abcMapping());
    o.maxErrors = 1000;
    CsvImportStats stats;
    QCOMPARE(runImport(o, db, &stats), QStringLiteral("finished"));
    QCOMPARE(stats.rowsSkipped, kMaxReportedErrors + 50);
    QCOMPARE(stats.errors.size(), size_t(kMaxReportedErrors));
    QCOMPARE(stats.rowsImported, 1);
}

void TstCsvImport::readerUtf16BigEndianAndTruncation()
{
    const QString text = QStringLiteral(u"ñ,日本\n");
    QByteArray be("\xFE\xFF", 2);
    for (const QChar c : text) {
        be.append(char(c.unicode() >> 8));
        be.append(char(c.unicode() & 0xFF));
    }
    QCOMPARE(readAllRecords(be, CsvFormat {}), QStringList { QStringLiteral(u"ñ|日本") });

    // A sequence cut off by the end of the file is an error, not silently dropped text.
    QString error;
    readAllRecords(QByteArray("a,b\n1,\xE6\x97"), CsvFormat {}, &error);
    QVERIFY(!error.isEmpty());
    error.clear();
    readAllRecords(be.left(be.size() - 1), CsvFormat {}, &error);
    QVERIFY(!error.isEmpty());

    // Bad bytes right after a CR at the start of a later chunk must not be read as data.
    QByteArray big(65536 - 1, 'a');
    big += "\r\xFF\xFE\n";
    error.clear();
    readAllRecords(big, CsvFormat {}, &error);
    QVERIFY(!error.isEmpty());
}

void TstCsvImport::importMissingFile()
{
    const QString db = dbPath(QStringLiteral("missing.db"));
    {
        Db d(db);
        d.exec("CREATE TABLE t(id INTEGER, name TEXT, score REAL)");
    }
    Error error;
    QCOMPARE(runImport(options(m_dir.filePath(QStringLiteral("absent.csv")), abcMapping()), db,
                       nullptr, &error),
             QStringLiteral("failed"));
    QVERIFY(!error.message.isEmpty());

    // Nothing mapped: refused before touching the file or the database.
    const QString file = writeFile(QStringLiteral("nomap.csv"), "a\n1\n");
    QCOMPARE(runImport(options(file, { { "id", ValueType::Int64, -1 } }), db, nullptr, &error),
             QStringLiteral("failed"));
}

void TstCsvImport::importCancelRollsBack()
{
    const QString db = dbPath(QStringLiteral("cancel.db"));
    {
        Db d(db);
        d.exec("CREATE TABLE t(id INTEGER, name TEXT, score REAL)");
    }
    QByteArray text = "id,name,score\n";
    for (int i = 0; i < 300000; ++i)
        text += QByteArray::number(i) + ",name" + QByteArray::number(i) + ",1.5\n";
    const QString file = writeFile(QStringLiteral("cancel.csv"), text);

    auto session = openSession(db);
    QVERIFY(session);
    CsvImporter importer(options(file, abcMapping()));
    QSignalSpy progress(&importer, &CsvImporter::progress);
    QSignalSpy cancelled(&importer, &CsvImporter::cancelled);
    QSignalSpy finished(&importer, &CsvImporter::finished);
    importer.start(std::move(session));
    QTRY_VERIFY_WITH_TIMEOUT(progress.count() > 0, 30000);
    importer.cancel();
    QTRY_VERIFY_WITH_TIMEOUT(cancelled.count() + finished.count() > 0, 30000);
    QCOMPARE(cancelled.count(), 1);
    QCOMPARE(finished.count(), 0);
    Db d(db);
    QCOMPARE(d.scalar("SELECT count(*) FROM t"), QStringLiteral("0"));
}

void TstCsvImport::importManyRows()
{
    // The 1 M-row criterion is measured in Release (docs/PERFORMANCE.md); this checks that
    // several thousand statements in one transaction end up complete and in order.
    const QString db = dbPath(QStringLiteral("many.db"));
    {
        Db d(db);
        d.exec("CREATE TABLE t(id INTEGER, name TEXT, score REAL)");
    }
    constexpr int kRows = 100000;
    QByteArray text = "id,name,score\n";
    for (int i = 0; i < kRows; ++i)
        text += QByteArray::number(i) + ",name" + QByteArray::number(i) + ",0.5\n";
    const QString file = writeFile(QStringLiteral("many.csv"), text);
    CsvImportStats stats;
    QCOMPARE(runImport(options(file, abcMapping()), db, &stats), QStringLiteral("finished"));
    QCOMPARE(stats.rowsImported, kRows);
    Db d(db);
    QCOMPARE(d.scalar("SELECT count(*) FROM t"), QString::number(kRows));
    QCOMPARE(d.scalar("SELECT sum(id) FROM t"), QString::number(qint64(kRows) * (kRows - 1) / 2));
}

void TstCsvImport::roundTripWithExporter()
{
    const QString db = dbPath(QStringLiteral("rt.db"));
    {
        Db d(db);
        d.exec("CREATE TABLE src(id INTEGER, name TEXT, score REAL, flag INTEGER, blob BLOB, note "
               "TEXT)");
        d.exec("INSERT INTO src VALUES (1,'plain',1.5,1,x'00ff61','a'),"
               // An empty blob would come back as NULL: the H5 CSV writes both as an empty field.
               "(2,'has,comma \"q\"',-0.25,0,x'01',NULL),"
               "(3,'multi\nline ñ 日本',0.1,NULL,NULL,'tab\there')");
        d.exec("CREATE TABLE dst(id INTEGER, name TEXT, score REAL, flag INTEGER, blob BLOB, note "
               "TEXT)");
    }
    const QString csv = m_dir.filePath(QStringLiteral("rt.csv"));
    {
        auto session = openSession(db);
        QVERIFY(session);
        ExportOptions eo;
        eo.format = ExportFormat::Csv;
        eo.filePath = csv;
        Exporter exporter(eo);
        QSignalSpy done(&exporter, &Exporter::finished);
        exporter.start(std::move(session),
                       Statement { QStringLiteral("SELECT * FROM src ORDER BY id"), {}, 500 });
        QTRY_COMPARE_WITH_TIMEOUT(done.count(), 1, 30000);
    }
    CsvImportOptions o = options(csv,
                                 { { "id", ValueType::Int64, 0 },
                                   { "name", ValueType::Text, 1 },
                                   { "score", ValueType::Double, 2 },
                                   { "flag", ValueType::Int64, 3 },
                                   { "blob", ValueType::Bytes, 4 },
                                   { "note", ValueType::Text, 5 } },
                                 QStringLiteral("dst"));
    CsvImportStats stats;
    QCOMPARE(runImport(o, db, &stats), QStringLiteral("finished"));
    QCOMPARE(stats.rowsImported, 3);
    Db d(db);
    QCOMPARE(d.scalar("SELECT count(*) FROM (SELECT * FROM src EXCEPT SELECT * FROM dst)"),
             QStringLiteral("0"));
    QCOMPARE(d.scalar("SELECT count(*) FROM (SELECT * FROM dst EXCEPT SELECT * FROM src)"),
             QStringLiteral("0"));
    QCOMPARE(d.scalar("SELECT hex(blob) FROM dst WHERE id = 1"), QStringLiteral("00FF61"));
}

QTEST_MAIN(TstCsvImport)
#include "tst_csv_import.moc"
