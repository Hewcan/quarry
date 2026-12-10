#include <quarry/core_api.h>

#include <QtTest>

using namespace quarry;
using namespace quarry::api;

class TstCoreApi : public QObject
{
    Q_OBJECT

private slots:
    void commandsRoundTrip_data()
    {
        QTest::addColumn<QString>("type");
        QTest::newRow("open") << "openConnection";
        QTest::newRow("run") << "runQuery";
        QTest::newRow("fetch") << "fetchMore";
        QTest::newRow("children") << "listChildren";
        QTest::newRow("describe") << "describeTable";
        QTest::newRow("apply") << "applyChanges";
        QTest::newRow("cancel") << "cancelOperation";
        QTest::newRow("close") << "closeSession";
    }

    void commandsRoundTrip()
    {
        QFETCH(QString, type);
        const ObjectPath path { { "main", "t" }, ObjectKind::Table };
        QHash<QString, Command> all {
            { "openConnection",
              OpenConnection { QUuid::createUuid(), "sqlite", { { "file", "x.db" } } } },
            { "runQuery", RunQuery { 3, "select ?", { 1, "a" }, 50 } },
            { "fetchMore", FetchMore { 3, 100 } },
            { "listChildren", listTables(3, 9, path) },
            { "describeTable", DescribeTable { 3, 10, path } },
            { "applyChanges", ApplyChanges { 3, { { "delete from t", {}, true } } } },
            { "cancelOperation", CancelOperation { 3 } },
            { "closeSession", CloseSession { 3 } },
        };
        const Command &original = all.value(type);
        const QJsonObject json = toJson(original);
        QCOMPARE(json.value("type").toString(), type);
        // Through text, as a transport would do.
        const QByteArray bytes = QJsonDocument(json).toJson(QJsonDocument::Compact);
        const auto back = commandFromJson(QJsonDocument::fromJson(bytes).object());
        if (!back.has_value())
            QFAIL("command did not round-trip");
        QCOMPARE(back->index(), original.index());
        QCOMPARE(toJson(*back), json);
        QCOMPARE(sessionOf(*back), sessionOf(original));
    }

    void commandsDoNotCarrySecrets()
    {
        const QJsonObject json
            = toJson(Command { OpenConnection { QUuid::createUuid(), "pg", {} } });
        QVERIFY(!json.contains("password"));
        QVERIFY(!json.contains("secrets"));
    }

    void eventsRoundTrip()
    {
        const ObjectPath path { { "main", "t" }, ObjectKind::Table };
        const Error error { ErrorKind::Syntax, "Bad SQL", "near x", "42601", 7 };
        QueryFinished finished;
        finished.session = 2;
        finished.elapsedMs = 12;
        finished.rowsFetched = 40;
        finished.affectedRows = 3;
        finished.notices = { "n1" };
        finished.atEnd = true;
        TableDescribed described;
        described.session = 2;
        described.requestId = 5;
        described.table = path;
        ColumnDef idColumn;
        idColumn.name = "id";
        described.details.columns.push_back(idColumn);
        described.details.primaryKey = QStringList { "id" };
        const std::vector<Event> events {
            SessionOpened { 2, { "SQLite", "3.50" } },
            SessionFailed { 2, error },
            QueryStarted { 2 },
            ColumnsReady { 2, { "a", "b" } },
            BatchReceived { 2, 40 },
            finished,
            QueryFailed { 2, error },
            QueryCancelled { 2 },
            ChildrenListed { 2, 4, path, { SchemaNode { path, "t", true, "~3 rows" } } },
            ChildrenFailed { 2, 4, path, error },
            described,
            DescribeFailed { 2, 5, path, error },
            ChangesApplied { 2, 3 },
            ChangesFailed { 2, 1, error },
            SchemaChanged { 2 },
            SessionClosed { 2 },
        };
        QCOMPARE(events.size(), std::variant_size_v<Event>);
        for (const Event &e : events) {
            const QJsonObject json = toJson(e);
            const auto back = eventFromJson(
                QJsonDocument::fromJson(QJsonDocument(json).toJson(QJsonDocument::Compact))
                    .object());
            if (!back.has_value())
                QFAIL(qPrintable(json.value("type").toString()));
            QCOMPARE(back->index(), e.index());
            QCOMPARE(toJson(*back), json);
            QCOMPARE(sessionOf(*back), quint64(2));
        }
    }

    void unknownTypeIsRejected()
    {
        QVERIFY(!commandFromJson({ { "type", "dropEverything" } }).has_value());
        QVERIFY(!eventFromJson({}).has_value());
    }
};

QTEST_GUILESS_MAIN(TstCoreApi)
#include "tst_core_api.moc"
