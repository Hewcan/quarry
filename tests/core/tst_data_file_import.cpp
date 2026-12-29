#include <quarry/data_file_import.h>

#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtEndian>
#include <QtTest>

#include <memory>
#include <sqlite3.h>
#include <zlib.h>

using namespace quarry;
using namespace Qt::StringLiterals;

namespace {

void writeFile(const QString &path, const QByteArray &bytes)
{
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    QCOMPARE(file.write(bytes), bytes.size());
}

// ---- XLSX fixtures ----------------------------------------------------------------------------

struct Part
{
    QByteArray name;
    QByteArray data;
};

template<typename T> void put(QByteArray &to, T value)
{
    const T little = qToLittleEndian(value);
    to.append(reinterpret_cast<const char *>(&little), sizeof little);
}

QByteArray deflated(const QByteArray &data)
{
    z_stream stream {};
    if (deflateInit2(&stream, Z_BEST_COMPRESSION, Z_DEFLATED, -MAX_WBITS, 8, Z_DEFAULT_STRATEGY)
        != Z_OK)
        return {};
    QByteArray out(static_cast<qsizetype>(deflateBound(&stream, static_cast<uLong>(data.size()))),
                   Qt::Uninitialized);
    stream.next_in = reinterpret_cast<Bytef *>(const_cast<char *>(data.constData()));
    stream.avail_in = static_cast<uInt>(data.size());
    stream.next_out = reinterpret_cast<Bytef *>(out.data());
    stream.avail_out = static_cast<uInt>(out.size());
    deflate(&stream, Z_FINISH);
    out.resize(static_cast<qsizetype>(stream.total_out));
    deflateEnd(&stream);
    return out;
}

QByteArray zipFile(const std::vector<Part> &parts, bool compress)
{
    QByteArray out;
    QByteArray directory;
    for (const Part &part : parts) {
        const QByteArray body = compress ? deflated(part.data) : part.data;
        const auto crc
            = static_cast<quint32>(crc32(0, reinterpret_cast<const Bytef *>(part.data.constData()),
                                         static_cast<uInt>(part.data.size())));
        const auto offset = static_cast<quint32>(out.size());
        const auto common = [&](QByteArray &to) {
            put<quint16>(to, 20);
            put<quint16>(to, 0);
            put<quint16>(to, compress ? 8 : 0);
            put<quint32>(to, 0);
            put<quint32>(to, crc);
            put<quint32>(to, static_cast<quint32>(body.size()));
            put<quint32>(to, static_cast<quint32>(part.data.size()));
            put<quint16>(to, static_cast<quint16>(part.name.size()));
            put<quint16>(to, 0);
        };
        put<quint32>(out, 0x04034b50);
        common(out);
        out += part.name + body;
        put<quint32>(directory, 0x02014b50);
        put<quint16>(directory, 20);
        common(directory);
        put<quint16>(directory, 0);
        put<quint16>(directory, 0);
        put<quint16>(directory, 0);
        put<quint32>(directory, 0);
        put<quint32>(directory, offset);
        directory += part.name;
    }
    const auto start = static_cast<quint32>(out.size());
    out += directory;
    put<quint32>(out, 0x06054b50);
    put<quint32>(out, 0);
    put<quint16>(out, static_cast<quint16>(parts.size()));
    put<quint16>(out, static_cast<quint16>(parts.size()));
    put<quint32>(out, static_cast<quint32>(directory.size()));
    put<quint32>(out, start);
    put<quint16>(out, 0);
    return out;
}

// Sheets are given as the content of <sheetData>.
std::vector<Part> workbook(const std::vector<std::pair<QByteArray, QByteArray>> &sheets,
                           const QByteArray &sharedStrings = {}, bool date1904 = false)
{
    QByteArray list;
    QByteArray rels;
    std::vector<Part> parts;
    for (size_t i = 0; i < sheets.size(); ++i) {
        const QByteArray n = QByteArray::number(qulonglong(i) + 1);
        list += "<sheet name=\"" + sheets[i].first + "\" sheetId=\"" + n + "\" r:id=\"rId" + n
            + "\"/>";
        rels += "<Relationship Id=\"rId" + n + "\" Type=\"x/worksheet\" Target=\"worksheets/s" + n
            + ".xml\"/>";
        parts.push_back(
            { "xl/worksheets/s" + n + ".xml",
              "<worksheet><sheetData>" + sheets[i].second + "</sheetData></worksheet>" });
    }
    rels += "<Relationship Id=\"rIdS\" Type=\"x/sharedStrings\" Target=\"sharedStrings.xml\"/>"
            "<Relationship Id=\"rIdT\" Type=\"x/styles\" Target=\"/xl/styles.xml\"/>";
    parts.push_back({ "xl/workbook.xml",
                      QByteArray("<workbook xmlns:r=\"urn:r\"><workbookPr date1904=\"")
                          + (date1904 ? "1" : "0") + "\"/><sheets>" + list
                          + "</sheets></workbook>" });
    parts.push_back(
        { "xl/_rels/workbook.xml.rels", "<Relationships>" + rels + "</Relationships>" });
    parts.push_back({ "xl/sharedStrings.xml", "<sst>" + sharedStrings + "</sst>" });
    // Styles: 0 general, 1 built-in date, 2 custom date and time, 3 custom number, 4 time.
    parts.push_back(
        { "xl/styles.xml",
          "<styleSheet><numFmts><numFmt numFmtId=\"164\" formatCode=\"dd/mm/yyyy\\ hh:mm\"/>"
          "<numFmt numFmtId=\"165\" formatCode=\"#,##0.00 &quot;days&quot;\"/></numFmts>"
          "<cellStyleXfs><xf numFmtId=\"14\"/></cellStyleXfs>"
          "<cellXfs><xf numFmtId=\"0\"/><xf numFmtId=\"14\"/><xf numFmtId=\"164\"/>"
          "<xf numFmtId=\"165\"/><xf numFmtId=\"20\"/></cellXfs></styleSheet>" });
    return parts;
}

// ---- reading back -----------------------------------------------------------------------------

// Each row as its values joined with '|'; NULL is "~".
QStringList query(const QString &database, const QString &sql)
{
    sqlite3 *db = nullptr;
    sqlite3_stmt *stmt = nullptr;
    QStringList rows;
    if (sqlite3_open_v2(database.toUtf8().constData(), &db, SQLITE_OPEN_READWRITE, nullptr)
            == SQLITE_OK
        && sqlite3_prepare_v2(db, sql.toUtf8().constData(), -1, &stmt, nullptr) == SQLITE_OK) {
        while (sqlite3_step(stmt) == SQLITE_ROW) {
            QStringList row;
            for (int c = 0; c < sqlite3_column_count(stmt); ++c)
                row << (sqlite3_column_type(stmt, c) == SQLITE_NULL
                            ? QStringLiteral("~")
                            : QString::fromUtf8(
                                  reinterpret_cast<const char *>(sqlite3_column_text(stmt, c))));
            rows << row.join(u'|');
        }
    } else {
        rows << QStringLiteral("error: %1").arg(QString::fromUtf8(sqlite3_errmsg(db)));
    }
    sqlite3_finalize(stmt);
    sqlite3_close(db);
    return rows;
}

void execute(const QString &database, const char *sql)
{
    sqlite3 *db = nullptr;
    QCOMPARE(sqlite3_open(database.toUtf8().constData(), &db), SQLITE_OK);
    QCOMPARE(sqlite3_exec(db, sql, nullptr, nullptr, nullptr), SQLITE_OK);
    sqlite3_close(db);
}

struct Outcome
{
    bool finished = false;
    bool cancelled = false;
    DataImportResult result;
    Error error;
};

Outcome run(DataImportOptions options)
{
    DataFileImporter importer;
    QSignalSpy finished(&importer, &DataFileImporter::finished);
    QSignalSpy failed(&importer, &DataFileImporter::failed);
    QSignalSpy cancelled(&importer, &DataFileImporter::cancelled);
    importer.start(std::move(options));
    Outcome outcome;
    if (!QTest::qWaitFor([&] { return finished.count() + failed.count() + cancelled.count() > 0; },
                         20000))
        return outcome;
    outcome.finished = !finished.isEmpty();
    outcome.cancelled = !cancelled.isEmpty();
    if (outcome.finished)
        outcome.result = finished.at(0).at(0).value<DataImportResult>();
    if (!failed.isEmpty())
        outcome.error = failed.at(0).at(0).value<Error>();
    return outcome;
}

} // namespace

class TstDataFileImport : public QObject
{
    Q_OBJECT

private slots:
    void init() { m_dir = std::make_unique<QTemporaryDir>(); }
    void recognizesExtensions();
    void detectsDelimiter_data();
    void detectsDelimiter();
    void readsLatin1AndQuotes();
    void infersTypes();
    void namesColumns();
    void avoidsExistingNames();
    void checksDatabaseRules();
    void rollsBackOnError();
    void cancels();
    void destructionStopsTheImport();
    void reportsBusyDatabase();
    void readsWorkbook_data();
    void readsWorkbook();
    void readsDates1904();
    void rejectsBrokenWorkbooks_data();
    void rejectsBrokenWorkbooks();

private:
    QString path(const char *name) const { return m_dir->filePath(QString::fromLatin1(name)); }

    QString file(const char *name, const QByteArray &bytes) const
    {
        const QString p = path(name);
        writeFile(p, bytes);
        return p;
    }

    DataImportOptions newDatabase(const QString &source, const QString &table = u"t"_s) const
    {
        return { path("out.db"), true, { { source, QString(), table } } };
    }

    std::unique_ptr<QTemporaryDir> m_dir;
};

void TstDataFileImport::recognizesExtensions()
{
    QVERIFY(isDataFile(u"a.CSV"_s));
    QVERIFY(isDataFile(u"a.tsv"_s));
    QVERIFY(isDataFile(u"dir/a.xlsx"_s));
    QVERIFY(!isDataFile(u"a.xls"_s));
    QVERIFY(!isDataFile(u"csv"_s));
}

void TstDataFileImport::detectsDelimiter_data()
{
    QTest::addColumn<QString>("name");
    QTest::addColumn<QByteArray>("bytes");
    QTest::newRow("comma") << u"a.csv"_s << QByteArray("a,b\n1,2\n");
    QTest::newRow("semicolon") << u"a.csv"_s << QByteArray("\n a ; b \n1;2\n");
    QTest::newRow("tab") << u"a.csv"_s << QByteArray("a\tb\r\n1\t2\r\n");
    QTest::newRow("quoted commas") << u"a.csv"_s << QByteArray("\"a,,,\";b\n1;2\n");
    QTest::newRow("tsv") << u"a.tsv"_s << QByteArray("a\tb\n1\t2\n");
    QTest::newRow("bom") << u"a.csv"_s << QByteArray("\xef\xbb\xbf\"a\";b\n1;2\n");
}

void TstDataFileImport::detectsDelimiter()
{
    QFETCH(QString, name);
    QFETCH(QByteArray, bytes);
    const QString source = m_dir->filePath(name);
    writeFile(source, bytes);
    const auto tables = inspectDataFile(source);
    QVERIFY(tables);
    QCOMPARE(tables->size(), size_t(1));
    const DataFileTable &table = tables->front();
    QCOMPARE(table.tableName, u"a"_s);
    QVERIFY(table.sheet.isEmpty());
    QCOMPARE(table.columns.size(), size_t(2));
    QVERIFY(table.columns[1].name == u"b"_s);
    QCOMPARE(table.previewRows.size(), size_t(1));
    QCOMPARE(table.previewRows.front(), (QStringList { u"1"_s, u"2"_s }));
}

void TstDataFileImport::readsLatin1AndQuotes()
{
    // The invalid byte sits after the preview: the encoding comes from the whole file.
    QByteArray bytes = "name,note\n\"A, \"\"b\"\"\",\"two\nlines\"\n";
    for (int i = 0; i < 30; ++i)
        bytes += "x,y\n";
    bytes += "Espa\xf1"
             "a,z\n";
    const QString source = file("a.csv", bytes);
    const auto tables = inspectDataFile(source, 1);
    QVERIFY(tables);
    QCOMPARE(tables->front().previewRows.size(), size_t(1));
    const Outcome outcome = run(newDatabase(source));
    QVERIFY2(outcome.finished, qPrintable(outcome.error.message + outcome.error.detail));
    QCOMPARE(outcome.result.tables.front().rows, 32);
    const QStringList rows = query(path("out.db"), u"SELECT name, note FROM t"_s);
    QCOMPARE(rows.first(), u"A, \"b\"|two\nlines"_s);
    QCOMPARE(rows.last(),
             QString::fromUtf8("Espa\xc3\xb1"
                               "a|z"));
}

void TstDataFileImport::infersTypes()
{
    const QString source = file("a.csv",
                                "int,real,zeros,big,empty,mixed,late,exp\n"
                                "1,1.5,007,9223372036854775808,,1,1,1e3\n"
                                "-20,2,12,1,,a,2,-0.5\n"
                                ",,,,,,x,\n");
    const auto tables = inspectDataFile(source, 2);
    QVERIFY(tables);
    QCOMPARE(tables->front().columns[6].type, DataColumnType::Integer); // preview rows only
    const Outcome outcome = run(newDatabase(source));
    QVERIFY2(outcome.finished, qPrintable(outcome.error.message + outcome.error.detail));
    QCOMPARE(query(path("out.db"), u"SELECT type FROM pragma_table_info('t')"_s),
             (QStringList { u"INTEGER"_s, u"REAL"_s, u"TEXT"_s, u"TEXT"_s, u"TEXT"_s, u"TEXT"_s,
                            u"TEXT"_s, u"REAL"_s }));
    const QStringList rows = query(path("out.db"), u"SELECT * FROM t"_s);
    QCOMPARE(rows.at(0), u"1|1.5|007|9223372036854775808|~|1|1|1000.0"_s);
    QCOMPARE(rows.at(2), u"~|~|~|~|~|~|x|~"_s);
}

void TstDataFileImport::namesColumns()
{
    const QString source = file("a.csv", " a ,,A,a_2,\"q\"\"\"\n1\n");
    const Outcome outcome = run(newDatabase(source, u"we\"ird"_s));
    QVERIFY2(outcome.finished, qPrintable(outcome.error.message + outcome.error.detail));
    QCOMPARE(query(path("out.db"), u"SELECT name FROM pragma_table_info('we\"ird')"_s),
             (QStringList { u"a"_s, u"column_2"_s, u"A_2"_s, u"a_2_2"_s, u"q\""_s }));
    QCOMPARE(query(path("out.db"), u"SELECT * FROM \"we\"\"ird\""_s),
             QStringList { u"1|~|~|~|~"_s });
}

void TstDataFileImport::avoidsExistingNames()
{
    const QString database = path("old.db");
    execute(database,
            "CREATE TABLE Sales(x); INSERT INTO Sales VALUES(1);"
            "CREATE VIEW sales_2 AS SELECT 1; CREATE INDEX sales_3 ON Sales(x)");
    const QString source = file("a.csv", "a\n1\n");
    const DataImportTable table { source, QString(), u"sales"_s };
    const Outcome outcome = run({ database, false, { table, table } });
    QVERIFY2(outcome.finished, qPrintable(outcome.error.message + outcome.error.detail));
    QCOMPARE(outcome.result.tables.at(0).tableName, u"sales_4"_s);
    QCOMPARE(outcome.result.tables.at(1).tableName, u"sales_5"_s);
    QCOMPARE(query(database, u"SELECT x FROM Sales"_s), QStringList { u"1"_s });
}

void TstDataFileImport::checksDatabaseRules()
{
    const QString source = file("a.csv", "a\n1\n");
    const QString existing = file("there.db", "keep me");

    Outcome outcome = run({ existing, true, { { source, QString(), u"t"_s } } });
    QCOMPARE(outcome.error.kind, ErrorKind::Constraint);
    outcome = run({ u":memory:"_s, false, { { source, QString(), u"t"_s } } });
    QCOMPARE(outcome.error.kind, ErrorKind::NotFound);
    // An Excel/CSV connection has no file yet: it is created, and removed again on failure.
    outcome = run({ path("missing.db"), false, { { path("no.csv"), QString(), u"t"_s } } });
    QVERIFY(!outcome.finished);
    QVERIFY(!QFileInfo::exists(path("missing.db")));
    outcome = run({ path("missing.db"), false, { { source, QString(), u"t"_s } } });
    QVERIFY2(outcome.finished, qPrintable(outcome.error.message + outcome.error.detail));
    QCOMPARE(query(path("missing.db"), u"SELECT a FROM t"_s), QStringList { u"1"_s });
    outcome = run({ existing, false, { { source, QString(), u"t"_s } } });
    QCOMPARE(outcome.error.kind, ErrorKind::Driver);

    QFile file(existing);
    QVERIFY(file.open(QIODevice::ReadOnly));
    QCOMPARE(file.readAll(), QByteArray("keep me"));
}

void TstDataFileImport::rollsBackOnError()
{
    const QString good = file("good.csv", "a\n1\n");
    const QString bad = file("bad.csv", "a,b\n1,2\n1,2,3\n");
    const std::vector<DataImportTable> tables { { good, QString(), u"good"_s },
                                                { bad, QString(), u"bad"_s } };

    Outcome outcome = run({ path("new.db"), true, tables });
    QVERIFY(!outcome.finished);
    QVERIFY2(outcome.error.message.contains(u'3'), qPrintable(outcome.error.message));
    QVERIFY(!QFileInfo::exists(path("new.db")));

    const QString database = path("old.db");
    execute(database, "CREATE TABLE keep(x)");
    outcome = run({ database, false, tables });
    QVERIFY(!outcome.finished);
    QCOMPARE(query(database, u"SELECT name FROM sqlite_schema"_s), QStringList { u"keep"_s });
}

void TstDataFileImport::cancels()
{
    const QString source = file("a.csv", "a\n" + QByteArray("1\n").repeated(400000));
    DataFileImporter importer;
    importer.cancel(); // idle: nothing
    QSignalSpy finished(&importer, &DataFileImporter::finished);
    QSignalSpy failed(&importer, &DataFileImporter::failed);
    QSignalSpy cancelled(&importer, &DataFileImporter::cancelled);
    connect(&importer, &DataFileImporter::progress, &importer, &DataFileImporter::cancel);
    importer.start(newDatabase(source));
    QTRY_COMPARE_WITH_TIMEOUT(cancelled.count(), 1, 20000);
    QCOMPARE(finished.count(), 0);
    QCOMPARE(failed.count(), 0);
    QVERIFY(!QFileInfo::exists(path("out.db")));
}

void TstDataFileImport::destructionStopsTheImport()
{
    const QString source = file("a.csv", "a\n" + QByteArray("1\n").repeated(400000));
    auto importer = std::make_unique<DataFileImporter>();
    importer->start(newDatabase(source));
    importer.reset();
    QVERIFY(!QFileInfo::exists(path("out.db")));
}

void TstDataFileImport::reportsBusyDatabase()
{
    const QString database = path("old.db");
    execute(database, "CREATE TABLE keep(x)");
    sqlite3 *db = nullptr;
    QCOMPARE(sqlite3_open(database.toUtf8().constData(), &db), SQLITE_OK);
    QCOMPARE(sqlite3_exec(db, "BEGIN IMMEDIATE", nullptr, nullptr, nullptr), SQLITE_OK);
    const Outcome outcome
        = run({ database, false, { { file("a.csv", "a\n1\n"), QString(), u"t"_s } } });
    sqlite3_close(db);
    QCOMPARE(outcome.error.kind, ErrorKind::Connection);
    QVERIFY(QFileInfo::exists(database));
}

void TstDataFileImport::readsWorkbook_data()
{
    QTest::addColumn<bool>("compress");
    QTest::newRow("stored") << false;
    QTest::newRow("deflated") << true;
}

void TstDataFileImport::readsWorkbook()
{
    QFETCH(bool, compress);
    const QByteArray strings = "<si><t>id</t></si><si><t>when</t></si>"
                               "<si><r><t>Ri</t></r><r><t xml:space=\"preserve\">ch </t></r>"
                               "<rPh><t>no</t></rPh></si>";
    const QByteArray first
        = "<row r=\"1\"><c r=\"A1\" t=\"s\"><v>0</v></c><c r=\"B1\" t=\"s\"><v>1</v></c>"
          "<c r=\"C1\" t=\"inlineStr\"><is><t>text</t></is></c></row>"
          "<row r=\"2\"><c r=\"A2\"><v>1</v></c><c r=\"B2\" s=\"1\"><v>45292</v></c>"
          "<c r=\"C2\" t=\"s\"><v>2</v></c></row>"
          "<row r=\"3\"><c r=\"A3\" s=\"3\"><v>2</v></c><c r=\"C3\" t=\"str\"><f>1+1</f>"
          "<v>cached</v></c><c r=\"E3\" t=\"b\"><v>1</v></c></row>"
          "<row r=\"4\"><c r=\"A4\" s=\"1\"/></row>"
          "<row r=\"5\"><c r=\"B5\" s=\"2\"><v>45292.5</v></c><c r=\"C5\" t=\"e\"><v>#N/A</v></c>"
          "<c r=\"D5\" s=\"4\"><v>0.25</v></c></row>";
    const QString source = file("a.xlsx",
                                zipFile(workbook({ { "Data", first },
                                                   { "Empty", "" },
                                                   { "Other", "<row><c><v>7</v></c></row>" } },
                                                 strings),
                                        compress));

    const auto tables = inspectDataFile(source);
    QVERIFY2(tables, qPrintable(tables ? QString() : tables.error().detail));
    QCOMPARE(tables->size(), size_t(2));
    QCOMPARE(tables->at(0).sheet, u"Data"_s);
    QCOMPARE(tables->at(0).columns.size(), size_t(5));
    QCOMPARE(tables->at(0).columns[3].name, u"column_4"_s);
    QCOMPARE(tables->at(1).sheet, u"Other"_s);
    QVERIFY(tables->at(1).previewRows.empty());

    const Outcome outcome
        = run({ path("out.db"),
                true,
                { { source, u"Data"_s, u"data"_s }, { source, u"Other"_s, u"other"_s } } });
    QVERIFY2(outcome.finished, qPrintable(outcome.error.message + outcome.error.detail));
    QCOMPARE(outcome.result.tables.at(0).rows, 3);
    QCOMPARE(query(path("out.db"), u"SELECT * FROM data"_s),
             (QStringList { u"1|2024-01-01|Rich |~|~"_s, u"2|~|cached|~|1"_s,
                            u"~|2024-01-01 12:00:00|#N/A|06:00:00|~"_s }));
    QCOMPARE(query(path("out.db"), u"SELECT type FROM pragma_table_info('data')"_s).first(),
             u"INTEGER"_s);
    QCOMPARE(query(path("out.db"), u"SELECT name FROM pragma_table_info('other')"_s),
             QStringList { u"7"_s });
}

void TstDataFileImport::readsDates1904()
{
    const QByteArray rows = "<row><c t=\"inlineStr\"><is><t>d</t></is></c></row>"
                            "<row><c s=\"1\"><v>1</v></c></row>";
    const QString source = file("a.xlsx", zipFile(workbook({ { "S", rows } }, {}, true), true));
    const auto tables = inspectDataFile(source);
    QVERIFY(tables);
    QCOMPARE(tables->front().previewRows.front(), QStringList { u"1904-01-02"_s });
}

void TstDataFileImport::rejectsBrokenWorkbooks_data()
{
    QTest::addColumn<QByteArray>("bytes");
    const std::vector<Part> parts = workbook({ { "S", "<row><c><v>1</v></c></row>" } });
    const QByteArray good = zipFile(parts, true);
    QTest::newRow("empty") << QByteArray();
    QTest::newRow("not a zip") << QByteArray("a,b\n1,2\n").repeated(10);
    QTest::newRow("truncated") << good.first(good.size() / 2);
    QByteArray corrupt = good;
    // The first entry's data starts after its 30-byte header and 20-byte name.
    QByteArray::iterator byte = corrupt.begin() + 55;
    *byte = static_cast<char>(~*byte);
    QTest::newRow("corrupt data") << corrupt;
    QByteArray badDirectory = good;
    const quint32 huge = 0x7fffffff;
    badDirectory.replace(badDirectory.size() - 6, 4, reinterpret_cast<const char *>(&huge), 4);
    QTest::newRow("directory offset") << badDirectory;
    QTest::newRow("bad shared index")
        << zipFile(workbook({ { "S", "<row><c t=\"s\"><v>9</v></c></row>" } }), true);
    QTest::newRow("bad reference")
        << zipFile(workbook({ { "S", "<row><c r=\"ZZZZ1\"><v>9</v></c></row>" } }), true);
    QTest::newRow("bad xml") << zipFile(workbook({ { "S", "<row>" } }), true);
    QTest::newRow("dtd") << zipFile({ { "xl/workbook.xml", "<!DOCTYPE a [<!ENTITY b \"c\">]><a/>" },
                                      { "xl/_rels/workbook.xml.rels", "<a/>" } },
                                    true);
}

void TstDataFileImport::rejectsBrokenWorkbooks()
{
    QFETCH(QByteArray, bytes);
    const QString source = file("a.xlsx", bytes);
    const auto tables = inspectDataFile(source);
    QVERIFY(!tables);
    QVERIFY(!tables.error().message.isEmpty());
    const Outcome outcome = run({ path("out.db"), true, { { source, u"S"_s, u"t"_s } } });
    QVERIFY(!outcome.finished);
    QVERIFY(!outcome.error.message.isEmpty());
    QVERIFY(!QFileInfo::exists(path("out.db")));
}

QTEST_GUILESS_MAIN(TstDataFileImport)
#include "tst_data_file_import.moc"
