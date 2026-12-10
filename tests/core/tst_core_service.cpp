#include <quarry/core_service.h>
#include <quarry/provider_registry.h>

#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

#include <sqlite3.h>

using namespace quarry;
using namespace quarry::api;

namespace {

bool createDatabase(const QString &file)
{
    sqlite3 *db = nullptr;
    if (sqlite3_open(file.toUtf8().constData(), &db) != SQLITE_OK)
        return false;
    const bool ok = sqlite3_exec(db,
                                 "CREATE TABLE t(id INTEGER PRIMARY KEY, v TEXT);"
                                 "INSERT INTO t(v) VALUES ('a'),('b'),('c');",
                                 nullptr, nullptr, nullptr)
        == SQLITE_OK;
    sqlite3_close(db);
    return ok;
}

} // namespace

class TstCoreService : public QObject
{
    Q_OBJECT

    // Registry before service: the plugin code must outlive the sessions.
    ProviderRegistry m_registry;
    QTemporaryDir m_dir;
    std::unique_ptr<CoreService> m_core;
    std::unique_ptr<QSignalSpy> m_events;

    OpenConnection openCommand() const
    {
        return OpenConnection { QUuid::createUuid(),
                                "sqlite",
                                { { "file", m_dir.filePath("t.db") } } };
    }

    // Events of `T` for `session` received so far.
    template<typename T> QList<T> eventsOf(SessionId session) const
    {
        QList<T> out;
        for (const QList<QVariant> &args : *m_events) {
            const auto e = args.at(0).value<Event>();
            if (const T *t = std::get_if<T>(&e); t != nullptr && sessionOf(e) == session)
                out.append(*t);
        }
        return out;
    }

    template<typename T> bool waitFor(SessionId session, int timeoutMs = 10000) const
    {
        return QTest::qWaitFor([&] { return !eventsOf<T>(session).isEmpty(); }, timeoutMs);
    }

    // Opens a session through dispatch() and returns its id (the first one of the service).
    SessionId open()
    {
        m_core->dispatch(openCommand());
        const SessionId id = m_lastId + 1;
        m_lastId = id;
        return waitFor<SessionOpened>(id) ? id : 0;
    }

    SessionId m_lastId = 0;

private slots:
    void init()
    {
        m_registry.scan(QStringLiteral(QUARRY_PLUGIN_DIR));
        QVERIFY(m_dir.isValid());
        QFile::remove(m_dir.filePath("t.db")); // each test starts from the same three rows
        QVERIFY(createDatabase(m_dir.filePath("t.db")));
        m_core = std::make_unique<CoreService>(&m_registry);
        m_events = std::make_unique<QSignalSpy>(m_core.get(), &CoreService::event);
        m_lastId = 0;
    }

    void cleanup()
    {
        m_events.reset();
        m_core.reset();
    }

    void openRunQueryAndListTables()
    {
        const SessionId id = open();
        QVERIFY(id != 0);

        m_core->dispatch(RunQuery { id, "SELECT id, v FROM t ORDER BY id", {}, 500 });
        QVERIFY(waitFor<QueryFinished>(id));
        const auto columns = eventsOf<ColumnsReady>(id);
        QCOMPARE(columns.size(), 1);
        QCOMPARE(columns.first().names, (QStringList { "id", "v" }));
        const auto finished = eventsOf<QueryFinished>(id).first();
        QCOMPARE(finished.rowsFetched, 3);
        QVERIFY(finished.atEnd);
        QVERIFY(!eventsOf<QueryStarted>(id).isEmpty());

        m_core->dispatch(listTables(id, 77, ObjectPath { {}, ObjectKind::Database }));
        QVERIFY(waitFor<ChildrenListed>(id));
        const auto listed = eventsOf<ChildrenListed>(id).first();
        QCOMPARE(listed.requestId, quint64(77)); // the caller's id, not the session's
        QVERIFY(!listed.nodes.empty());
    }

    void syntaxErrorIsAQueryFailedEvent()
    {
        const SessionId id = open();
        QVERIFY(id != 0);
        m_core->dispatch(RunQuery { id, "SELEC nope", {}, 500 });
        QVERIFY(waitFor<QueryFailed>(id));
        QVERIFY(eventsOf<SessionFailed>(id).isEmpty());
        QVERIFY(eventsOf<QueryFinished>(id).isEmpty());
    }

    void ddlRaisesSchemaChanged()
    {
        const SessionId id = open();
        QVERIFY(id != 0);
        m_core->dispatch(RunQuery { id, "SELECT 1", {}, 500 });
        QVERIFY(waitFor<QueryFinished>(id));
        QVERIFY(eventsOf<SchemaChanged>(id).isEmpty()); // a select changes nothing
        m_core->dispatch(RunQuery { id, "CREATE TABLE u(x)", {}, 500 });
        QVERIFY(waitFor<SchemaChanged>(id));
    }

    void applyChangesReportsAndRaisesSchemaChanged()
    {
        const SessionId id = open();
        QVERIFY(id != 0);
        m_core->dispatch(ApplyChanges { id, { { "DELETE FROM t WHERE id = 1", {}, true } } });
        QVERIFY(waitFor<ChangesApplied>(id));
        QCOMPARE(eventsOf<ChangesApplied>(id).first().statements, 1);
        QVERIFY(waitFor<SchemaChanged>(id));

        m_core->dispatch(ApplyChanges { id, { { "DELETE FROM t WHERE id = 999", {}, true } } });
        QVERIFY(waitFor<ChangesFailed>(id));
        QCOMPARE(eventsOf<ChangesFailed>(id).first().statementIndex, 0);
    }

    void describeEchoesCallerRequest()
    {
        const SessionId id = open();
        QVERIFY(id != 0);
        m_core->dispatch(
            DescribeTable { id, 5, ObjectPath { { "main", "t" }, ObjectKind::Table } });
        QVERIFY(waitFor<TableDescribed>(id));
        const auto d = eventsOf<TableDescribed>(id).first();
        QCOMPARE(d.requestId, quint64(5));
        QCOMPARE(d.details.columns.size(), size_t(2));
    }

    void unknownSessionFailsWithoutCrashing()
    {
        m_core->dispatch(RunQuery { 42, "SELECT 1", {}, 500 });
        QCOMPARE(eventsOf<QueryFailed>(42).size(), 1);
        m_core->dispatch(CloseSession { 42 }); // silent
    }

    void unavailableEngineIsASessionFailedEvent()
    {
        m_core->dispatch(OpenConnection { QUuid::createUuid(), "no-such-engine", {} });
        QVERIFY(waitFor<SessionFailed>(1));
        QCOMPARE(eventsOf<SessionFailed>(1).first().error.kind, ErrorKind::NotFound);
    }

    void closeEmitsSessionClosed()
    {
        const SessionId id = open();
        QVERIFY(id != 0);
        m_core->dispatch(CloseSession { id });
        QVERIFY(waitFor<SessionClosed>(id));
        QTRY_VERIFY(m_core->session(id) == nullptr);
    }

    void openSessionCallbackCanRefuse()
    {
        bool called = false;
        m_core->openSession(openCommand(), {}, this, [&](const Result<SessionId> &r) {
            called = r.has_value();
            return false; // the caller walked away
        });
        QTRY_VERIFY(called);
        QCOMPARE(eventsOf<SessionOpened>(1).size(), 0);
        QVERIFY(m_core->session(1) == nullptr);
    }

    void detachedSessionIsNoLongerReported()
    {
        std::unique_ptr<Session> detached;
        std::unique_ptr<QSignalSpy> opened;
        m_core->openSession(openCommand(), {}, this, [&](const Result<SessionId> &r) {
            detached = m_core->detachSession(r.value());
            // Inside the callback, as the controllers do: the answer is queued, so it is not lost.
            opened = std::make_unique<QSignalSpy>(detached.get(), &Session::opened);
            return false;
        });
        QTRY_VERIFY(detached != nullptr);
        QTRY_COMPARE(opened->size(), 1); // the service had already started opening it
        QCOMPARE(eventsOf<SessionOpened>(1).size(), 0);
        detached->close();
    }
};

QTEST_GUILESS_MAIN(TstCoreService)
#include "tst_core_service.moc"
