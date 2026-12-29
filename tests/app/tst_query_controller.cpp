#include "ui/connection_controller.h"
#include "ui/editor_tabs_model.h"
#include "ui/history_model.h"
#include "ui/query_controller.h"

#include <QAbstractItemModelTester>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

#include <memory>

using namespace quarry;
using namespace quarry::ui;

namespace {

constexpr int kWaitMs = 10000;
constexpr int kSlowMs = 60000; // a debug build counts slowly; the cancel ends it at once anyway

// Runs for far longer than any test waits and is interruptible (sqlite3_interrupt): a fast CI
// machine must not finish it before the cancel.
const QString kSlowSql = QStringLiteral(
    "WITH RECURSIVE c(x) AS (SELECT 1 UNION ALL SELECT x+1 FROM c WHERE x < 100000000000) "
    "SELECT count(*) FROM c");

// A host key checker without a server (the tunnel's login is the agent: no secret to ask for).
struct FakeChecker
{
    explicit FakeChecker(ConnectionPreflight &preflight, HostKeyStatus found)
        : p(preflight)
        , status(found)
    {
        HostKeyBackend h;
        h.check = [this](const SshTunnelConfig &) {
            QMetaObject::invokeMethod(
                &p,
                [this] {
                    HostKeyInfo info;
                    info.status = status;
                    info.keyType = QStringLiteral("ssh-ed25519");
                    info.fingerprint = QStringLiteral("SHA256:received");
                    info.knownFingerprint = QStringLiteral("SHA256:known");
                    p.onHostKeyChecked(info);
                },
                Qt::QueuedConnection);
        };
        h.cancel = [] {};
        h.accept = [this](const HostKeyInfo &info, bool) { p.onHostKeyAccepted(info); };
        p.setHostKeyBackend(h);
    }

    ConnectionPreflight &p;
    HostKeyStatus status;
};

} // namespace

// QueryController (H1.6) over the real SQLite plugin and files in a temporary directory: the
// plans, the stop at the first error, the error position, cancelling, the per-tab sessions and
// the SqlSafety confirmation. The keychain is never used (no connection of these tests has a
// password).
class TstQueryController : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir m_dir;
    int m_files = 0;

    // Declared in this order so the QueryController dies before the plugins' registry.
    struct Env
    {
        std::unique_ptr<ConnectionController> controller;
        std::unique_ptr<EditorTabsModel> tabs;
        std::unique_ptr<QueryController> queries;
        QString connection;
    };

    QString addConnection(ConnectionController &c, const QString &name, bool production = false,
                          bool recordHistory = true)
    {
        const QString file = m_dir.filePath(QStringLiteral("data-%1.db").arg(++m_files));
        c.prepare(QString());
        c.form()->setValue(0, file);
        QSignalSpy saved(&c, &ConnectionController::connectionSaved);
        const bool ok = c.save({ { QStringLiteral("id"), QString() },
                                 { QStringLiteral("providerId"), QStringLiteral("sqlite") },
                                 { QStringLiteral("name"), name },
                                 { QStringLiteral("colorIndex"), 2 },
                                 { QStringLiteral("production"), production },
                                 { QStringLiteral("recordHistory"), recordHistory },
                                 { QStringLiteral("passwordMode"), 1 } });
        if (!ok || !saved.wait(kWaitMs))
            return {};
        return saved.at(0).at(0).toString();
    }

    // The history of the controller's quarry.db, hooked to the QueryController.
    static std::unique_ptr<HistoryModel> attachHistory(Env &e)
    {
        auto h = std::make_unique<HistoryModel>();
        h->setDatabasePath(e.controller->databasePath());
        h->setConnections(e.controller.get());
        e.queries->setHistory(h.get());
        return h;
    }

    // Lists the history as the store holds it now (the records were queued before the search).
    static void list(HistoryModel &h)
    {
        QSignalSpy finished(&h, &HistoryModel::searchFinished);
        h.refresh();
        [&] { QTRY_VERIFY_WITH_TIMEOUT(finished.count() >= 1, kWaitMs); }();
    }

    static QString field(HistoryModel &h, int row, int role)
    {
        return h.data(h.index(row), role).toString();
    }

    // Saves a profile straight into the store, with the password mode the SQLite form would not
    // allow (the SQLite engine has no secret field). No password is ever stored.
    QString addProfile(ConnectionController &c, const QString &name, PasswordMode mode)
    {
        ConnectionProfile p;
        p.id = QUuid::createUuid();
        p.name = name;
        p.providerId = QStringLiteral("sqlite");
        p.values = { { QStringLiteral("file"),
                       m_dir.filePath(QStringLiteral("data-%1.db").arg(++m_files)) } };
        p.passwordMode = mode;
        c.model()->store()->save(p);
        const QString id = p.id.toString(QUuid::WithoutBraces);
        (void)QTest::qWaitFor([&] { return c.model()->indexOf(id) >= 0; }, kWaitMs);
        return id;
    }

    Env start(bool production = false)
    {
        Env e;
        e.controller = std::make_unique<ConnectionController>();
        e.controller->setDatabasePath(
            m_dir.filePath(QStringLiteral("quarry-%1.db").arg(++m_files)));
        e.controller->setProviderDirectory(QStringLiteral(QUARRY_PLUGIN_DIR));
        e.controller->loadProvidersNow();
        e.controller->start();
        [&] { QTRY_VERIFY_WITH_TIMEOUT(!e.controller->model()->loading(), kWaitMs); }();
        e.connection = addConnection(*e.controller, QStringLiteral("db"), production);
        e.tabs = std::make_unique<EditorTabsModel>();
        e.tabs->setDatabasePath(m_dir.filePath(QStringLiteral("tabs-%1.db").arg(++m_files)));
        e.tabs->setConnections(e.controller.get());
        e.tabs->setSaveDelay(60000);
        e.tabs->start();
        [&] { QTRY_VERIFY_WITH_TIMEOUT(e.tabs->loaded(), kWaitMs); }();
        e.queries = std::make_unique<QueryController>();
        e.queries->setTabs(e.tabs.get());
        return e;
    }

    // Opens a tab on the connection and returns its row.
    static int openTab(Env &e, const QString &connection = {})
    {
        return e.tabs->openTab(connection.isEmpty() ? e.connection : connection);
    }

    static QueryState *stateOf(Env &e, int row) { return e.queries->stateOf(e.tabs->idOf(row)); }

    // Sets the text and runs all of it (or the statement at the end).
    static QVariantMap run(Env &e, int row, const QString &sql, bool all = true)
    {
        e.tabs->setText(row, sql);
        return e.tabs->run(row, all, static_cast<int>(sql.size()));
    }

    static void waitFor(QueryState *s, const QString &state)
    {
        QTRY_COMPARE_WITH_TIMEOUT(s->state(), state, kSlowMs);
    }

    // The variables of the `call`-th variablesRequested(): [{name, value}].
    static QVariantList variablesOf(const QSignalSpy &asked, int call)
    {
        return asked.value(call).value(0).toMap().value(QStringLiteral("variables")).toList();
    }

private slots:
    // The fake engine answers "lose" with a lost connection.
    void aLostSessionIsDroppedSoTheNextRunOpensAnother()
    {
        Env e = start();
        e.controller->registry().setAllowedDrivers({ QStringLiteral("fake_tree") });
        e.controller->setProviderDirectory(QStringLiteral(QUARRY_FAKE_TREE_DIR));
        e.controller->loadProvidersNow();
        ConnectionProfile p;
        p.id = QUuid::createUuid();
        p.name = QStringLiteral("Fake");
        p.providerId = QStringLiteral("fake_tree");
        p.passwordMode = PasswordMode::None;
        e.controller->model()->store()->save(p);
        const QString id = p.id.toString(QUuid::WithoutBraces);
        QTRY_VERIFY_WITH_TIMEOUT(e.controller->model()->indexOf(id) >= 0, kWaitMs);
        const int row = openTab(e, id);
        run(e, row, QStringLiteral("lose"));
        QueryState *s = stateOf(e, row);
        waitFor(s, QStringLiteral("failed"));
        QVERIFY(s->connectionLost());
        QCOMPARE(e.queries->sessionCount(), 0);
    }

    void runningInANewTabKeepsTheEarlierResults()
    {
        Env e = start();
        const int row = openTab(e);
        run(e, row, QStringLiteral("SELECT 1"));
        QueryState *s = stateOf(e, row);
        waitFor(s, QStringLiteral("done"));
        e.tabs->setText(row, QStringLiteral("SELECT 2"));
        e.tabs->run(row, false, 8, true);
        QTRY_COMPARE_WITH_TIMEOUT(s->sets()->count(), 2, kWaitMs);
        waitFor(s, QStringLiteral("done"));
        QCOMPARE(s->sets()->at(0)->number, 1);
        QCOMPARE(s->sets()->at(1)->number, 2);
        QCOMPARE(s->sets()->at(0)->model->rows(), 1);
        run(e, row, QStringLiteral("SELECT 3"));
        waitFor(s, QStringLiteral("done"));
        QCOMPARE(s->sets()->count(), 1);
    }

    void reconnectClosesIdleSessionsButNotTransactions()
    {
        Env e = start();
        const int idle = openTab(e);
        run(e, idle, QStringLiteral("SELECT 1"));
        waitFor(stateOf(e, idle), QStringLiteral("done"));
        const int busy = openTab(e);
        e.queries->setTransactionMode(e.tabs->idOf(busy), true);
        run(e, busy, QStringLiteral("CREATE TABLE t(a)"));
        waitFor(stateOf(e, busy), QStringLiteral("done"));
        QTRY_VERIFY_WITH_TIMEOUT(stateOf(e, busy)->transactionOpen(), kWaitMs);
        QCOMPARE(e.queries->sessionCount(), 2);
        QCOMPARE(e.queries->reconnect(e.connection), 1);
        QCOMPARE(e.queries->sessionCount(), 1);
        run(e, idle, QStringLiteral("SELECT 2"));
        waitFor(stateOf(e, idle), QStringLiteral("done"));
    }

    void singleStatementAndRunAll()
    {
        Env e = start();
        const int row = openTab(e);
        QueryState *s = stateOf(e, row);
        QAbstractItemModelTester tester(s->messages(),
                                        QAbstractItemModelTester::FailureReportingMode::Fatal);
        QVERIFY(s != nullptr);
        QCOMPARE(s->state(), QStringLiteral("idle"));
        QCOMPARE(e.queries->sessionCount(), 0); // nothing before the first run
        QVERIFY(!e.queries->hasSession(e.tabs->idOf(row)));

        QSignalSpy said(e.queries.get(), &QueryController::announcement);
        const QVariantMap plan = run(
            e, row,
            QStringLiteral("CREATE TABLE t(a, b); INSERT INTO t VALUES (1,'x'),(2,'y'),(3,'z');"
                           " SELECT a, b FROM t"));
        QVERIFY(plan.value(QStringLiteral("ok")).toBool());
        QCOMPARE(s->state(), QStringLiteral("running")); // at once, never blocking
        QVERIFY(s->running());
        waitFor(s, QStringLiteral("done"));
        QVERIFY(!s->running());
        QVERIFY(e.queries->hasSession(e.tabs->idOf(row)));

        QCOMPARE(s->rows(), 3);
        QCOMPARE(s->columns(), (QStringList { QStringLiteral("a"), QStringLiteral("b") }));
        QVERIFY(s->atEnd());
        QVERIFY(s->hasSummary());
        QVERIFY(s->statusText().startsWith(QStringLiteral("3 rows · ")));
        QCOMPARE(s->messages()->count(), 3);
        const auto text = [&](int i) {
            return s->messages()->data(s->messages()->index(i), QueryMessagesModel::TextRole);
        };
        QCOMPARE(text(0).toString(), QStringLiteral("Statement 1 of 3: Done"));
        QCOMPARE(text(1).toString(), QStringLiteral("Statement 2 of 3: 3 rows affected"));
        QCOMPARE(text(2).toString(), QStringLiteral("Statement 3 of 3: 3 rows"));

        // Start (polite) per statement, then the end.
        QStringList said2;
        for (const auto &args : said)
            said2 << args.at(0).toString();
        QCOMPARE(said2.value(0), QStringLiteral("Running statement 1 of 3"));
        QCOMPARE(said2.value(1), QStringLiteral("Running statement 2 of 3"));
        QCOMPARE(said2.value(2), QStringLiteral("Running statement 3 of 3"));
        QVERIFY(said2.value(3).startsWith(QStringLiteral("Done: 3 rows in ")));
        QVERIFY(!said.at(3).at(1).toBool());

        // One statement (Mod+Enter): numbered like the editor says it ("Statement 3 of 3").
        e.tabs->setText(row,
                        QStringLiteral("SELECT 1; DELETE FROM t WHERE a = 1; SELECT * FROM t"));
        said.clear();
        e.tabs->run(row, false, 25); // inside the DELETE
        waitFor(s, QStringLiteral("done"));
        QCOMPARE(s->messages()->count(), 1);
        QCOMPARE(
            s->messages()->data(s->messages()->index(0), QueryMessagesModel::TextRole).toString(),
            QStringLiteral("Statement 2 of 3: 1 row affected"));
        QCOMPARE(said.value(0).value(0).toString(), QStringLiteral("Running statement 2 of 3"));
        QCOMPARE(said.value(1).value(0).toString(), QStringLiteral("1 row affected"));
    }

    void stopsAtTheFirstError()
    {
        Env e = start();
        const int row = openTab(e);
        QueryState *s = stateOf(e, row);
        QSignalSpy failed(e.queries.get(), &QueryController::planFailed);
        QSignalSpy said(e.queries.get(), &QueryController::announcement);
        run(e, row,
            QStringLiteral("CREATE TABLE t(a); SELECT * FROM nope; INSERT INTO t VALUES (1)"));
        waitFor(s, QStringLiteral("failed"));
        QCOMPARE(failed.count(), 1);
        QCOMPARE(s->messages()->count(), 2); // the first statement's result, then the error
        const QModelIndex err = s->messages()->index(1);
        QCOMPARE(s->messages()->data(err, QueryMessagesModel::KindRole).toString(),
                 QStringLiteral("error"));
        QVERIFY(!s->messages()->data(err, QueryMessagesModel::TextRole).toString().isEmpty());
        QVERIFY(!s->messages()->data(err, QueryMessagesModel::TypeRole).toString().isEmpty());
        QVERIFY(!s->messages()->data(err, QueryMessagesModel::DetailRole).toString().isEmpty());
        QCOMPARE(s->statusText(), QStringLiteral("Query failed"));
        // The error is assertive; the third statement never ran.
        QVERIFY(said.last().at(1).toBool());
        run(e, row, QStringLiteral("SELECT * FROM t"));
        waitFor(s, QStringLiteral("done"));
        QCOMPARE(s->rows(), 0);
        QVERIFY(s->errorOffset() < 0); // the next run clears the error
    }

    void errorPositionIsMappedToTheTabText()
    {
        Env e = start();
        const int row = openTab(e);
        QueryState *s = stateOf(e, row);
        QSignalSpy said(e.queries.get(), &QueryController::announcement);
        const QString sql = QStringLiteral("SELECT 1;\nSELECT * frm t;\nSELECT 3");
        run(e, row, sql);
        waitFor(s, QStringLiteral("failed"));
        const int begin = static_cast<int>(sql.indexOf(QLatin1String("SELECT * frm")));
        QVERIFY2(s->errorOffset() >= begin, qPrintable(QString::number(s->errorOffset())));
        QVERIFY(s->errorOffset() < sql.indexOf(QLatin1Char('3')));
        QCOMPARE(s->errorLine(), 2);
        QVERIFY(s->errorColumn() >= 1);
        QVERIFY(s->errorLength() >= 1);
        QVERIFY(said.last().at(0).toString().contains(
            QStringLiteral("Error at line 2, column %1").arg(s->errorColumn())));
        const QModelIndex err = s->messages()->index(s->messages()->count() - 1);
        QCOMPARE(s->messages()->data(err, QueryMessagesModel::LineRole).toInt(), 2);

        // Editing the text makes the position meaningless: the view clears it.
        s->clearError();
        QCOMPARE(s->errorOffset(), -1);

        // A text edited while the statement ran gets no position at all.
        e.tabs->setText(row, QStringLiteral("SELECT * frm t"));
        e.tabs->run(row, true, 0);
        e.tabs->setText(row, QStringLiteral("SELECT * frm t "));
        waitFor(s, QStringLiteral("failed"));
        QCOMPARE(s->errorOffset(), -1);
    }

    void cancelEndsAsCancelledNotAsError()
    {
        Env e = start();
        const int row = openTab(e);
        const QString tab = e.tabs->idOf(row);
        QueryState *s = stateOf(e, row);
        QSignalSpy failed(e.queries.get(), &QueryController::planFailed);
        QSignalSpy said(e.queries.get(), &QueryController::announcement);
        QElapsedTimer clock;
        run(e, row, kSlowSql + QStringLiteral("; SELECT 2"));
        clock.start();
        QTest::qWait(300);
        QCOMPARE(s->state(), QStringLiteral("running"));
        QVERIFY(s->statusText().startsWith(QStringLiteral("Running… 00:0")));
        e.queries->cancel(tab);
        waitFor(s, QStringLiteral("cancelled"));
        QVERIFY2(clock.elapsed() < 20000, "cancel must interrupt the statement");
        QCOMPARE(failed.count(), 0);
        QCOMPARE(s->statusText(), QStringLiteral("Query cancelled"));
        QCOMPARE(
            s->messages()->data(s->messages()->index(0), QueryMessagesModel::KindRole).toString(),
            QStringLiteral("cancelled"));
        QVERIFY(s->errorOffset() < 0);
        QCOMPARE(said.last().at(0).toString(), QStringLiteral("Query cancelled"));
        QVERIFY(!said.last().at(1).toBool()); // polite
        // The second statement did not run, and the session still works.
        run(e, row, QStringLiteral("SELECT 7"));
        waitFor(s, QStringLiteral("done"));
        QCOMPARE(s->rows(), 1);
        // Cancelling an idle tab does nothing.
        e.queries->cancel(tab);
        QCOMPARE(s->state(), QStringLiteral("done"));
    }

    void theElapsedTimeTicks()
    {
        Env e = start();
        const int row = openTab(e);
        QueryState *s = stateOf(e, row);
        QSignalSpy changed(s, &QueryState::changed);
        run(e, row, kSlowSql);
        // Wait for the tick itself: elapsedText() reads the clock, so it can show 00:01 a moment
        // before the 1 s timer fires.
        QTRY_VERIFY_WITH_TIMEOUT(changed.count() >= 2, 5000);
        QTRY_VERIFY_WITH_TIMEOUT(s->elapsedText() == QLatin1String("00:01"), 5000);
        QCOMPARE(s->statusText(), QStringLiteral("Running… 00:01"));
        e.queries->cancel(e.tabs->idOf(row));
        waitFor(s, QStringLiteral("cancelled"));
    }

    void aNewPlanCancelsTheOldOne()
    {
        Env e = start();
        const int row = openTab(e);
        QueryState *s = stateOf(e, row);
        QSignalSpy failed(e.queries.get(), &QueryController::planFailed);
        run(e, row, kSlowSql);
        QTest::qWait(200);
        QCOMPARE(s->state(), QStringLiteral("running"));
        run(e, row, QStringLiteral("SELECT 41 + 1 AS answer"));
        waitFor(s, QStringLiteral("done"));
        // The cancel of the old statement must not stop (or show up in) the new plan.
        QTest::qWait(200);
        QCOMPARE(s->state(), QStringLiteral("done"));
        QCOMPARE(s->rows(), 1);
        QCOMPARE(s->columns(), QStringList { QStringLiteral("answer") });
        QCOMPARE(s->messages()->count(), 1);
        QCOMPARE(failed.count(), 0);
        QCOMPARE(e.queries->sessionCount(), 1);
    }

    void tabsRunIndependently()
    {
        Env e = start();
        const int a = openTab(e);
        const int b = openTab(e);
        QVERIFY(a != b);
        QueryState *sa = stateOf(e, a);
        QueryState *sb = stateOf(e, b);
        run(e, a, kSlowSql);
        run(e, b, QStringLiteral("SELECT 5"));
        waitFor(sb, QStringLiteral("done"));
        QCOMPARE(sa->state(), QStringLiteral("running")); // the other tab was not touched
        QCOMPARE(e.queries->sessionCount(), 2);
        // `current` follows the current tab.
        e.tabs->setCurrentIndex(a);
        QCOMPARE(e.queries->current(), sa);
        e.tabs->setCurrentIndex(b);
        QCOMPARE(e.queries->current(), sb);
        e.queries->cancel(e.tabs->idOf(a));
        waitFor(sa, QStringLiteral("cancelled"));
    }

    void manualTransactionsIsolateTabsAndRollBack()
    {
        Env e = start();
        const int rowA = openTab(e);
        const int rowB = openTab(e);
        const QString idA = e.tabs->idOf(rowA);
        const QString idB = e.tabs->idOf(rowB);
        QueryState *a = stateOf(e, rowA);
        QueryState *b = stateOf(e, rowB);
        QVERIFY(!b->manualTransaction());
        QVERIFY(b->transactionText().isEmpty());

        run(e, rowA, QStringLiteral("CREATE TABLE t(a)"));
        waitFor(a, QStringLiteral("done"));

        QVERIFY(e.queries->setTransactionMode(idB, true));
        QVERIFY(b->manualTransaction());
        QCOMPARE(b->transactionText(), QStringLiteral("0 statements pending"));
        run(e, rowB, QStringLiteral("INSERT INTO t VALUES (1); INSERT INTO t VALUES (2)"));
        waitFor(b, QStringLiteral("done"));
        QTRY_COMPARE_WITH_TIMEOUT(b->pendingStatements(), 2, kWaitMs);
        QVERIFY(b->transactionOpen());
        QCOMPARE(b->transactionText(), QStringLiteral("2 statements pending"));
        QCOMPARE(e.queries->pendingStatements(idB), 2);
        QCOMPARE(e.queries->pendingStatementsTotal(), 2);
        // Leaving manual mode with statements pending is refused.
        QVERIFY(!e.queries->setTransactionMode(idB, false));

        // Tab A (auto-commit) does not see the uncommitted rows.
        run(e, rowA, QStringLiteral("SELECT * FROM t"));
        waitFor(a, QStringLiteral("done"));
        QCOMPARE(a->rows(), 0);

        QVERIFY(e.queries->rollbackTransaction(idB));
        QTRY_VERIFY_WITH_TIMEOUT(!b->transactionOpen(), kWaitMs);
        QCOMPARE(e.queries->pendingStatementsTotal(), 0);
        run(e, rowA, QStringLiteral("SELECT * FROM t"));
        waitFor(a, QStringLiteral("done"));
        QCOMPARE(a->rows(), 0);

        // The next run begins a new transaction; commit makes it visible.
        run(e, rowB, QStringLiteral("INSERT INTO t VALUES (3)"));
        waitFor(b, QStringLiteral("done"));
        QTRY_COMPARE_WITH_TIMEOUT(b->pendingStatements(), 1, kWaitMs);
        QCOMPARE(b->transactionText(), QStringLiteral("1 statement pending"));
        QVERIFY(e.queries->commitTransaction(idB));
        QTRY_VERIFY_WITH_TIMEOUT(!b->transactionOpen(), kWaitMs);
        run(e, rowA, QStringLiteral("SELECT * FROM t"));
        waitFor(a, QStringLiteral("done"));
        QCOMPARE(a->rows(), 1);

        // Nothing to commit: refused, and back to auto-commit is allowed.
        QVERIFY(!e.queries->commitTransaction(idB));
        QVERIFY(e.queries->setTransactionMode(idB, false));
        QVERIFY(!b->manualTransaction());
        QVERIFY(!e.queries->setTransactionMode(idA + QStringLiteral("x"), true));
    }

    void theSessionClosesWithTheTabTheConnectionChangeAndTheConnectionDelete()
    {
        Env e = start();
        const QString other = addConnection(*e.controller, QStringLiteral("other"));
        QVERIFY(!other.isEmpty());
        QSignalSpy count(e.queries.get(), &QueryController::sessionsChanged);

        // The tab closes.
        int row = openTab(e);
        QString tab = e.tabs->idOf(row);
        run(e, row, QStringLiteral("SELECT 1"));
        waitFor(stateOf(e, row), QStringLiteral("done"));
        QCOMPARE(e.queries->sessionCount(), 1);
        e.tabs->closeTab(row);
        QCOMPARE(e.queries->sessionCount(), 0);
        QVERIFY(!e.queries->hasSession(tab));
        QVERIFY(e.queries->stateOf(tab) == nullptr);

        // Its connection changes: the session and the results go.
        row = openTab(e);
        tab = e.tabs->idOf(row);
        run(e, row, QStringLiteral("SELECT 1"));
        waitFor(stateOf(e, row), QStringLiteral("done"));
        QVERIFY(e.queries->hasSession(tab));
        e.tabs->setConnection(row, other);
        QVERIFY(!e.queries->hasSession(tab));
        QCOMPARE(stateOf(e, row)->state(), QStringLiteral("idle"));
        run(e, row, QStringLiteral("SELECT 2")); // a new session, on the new connection
        waitFor(stateOf(e, row), QStringLiteral("done"));
        QVERIFY(e.queries->hasSession(tab));

        // The connection is deleted.
        QSignalSpy removed(e.controller.get(), &ConnectionController::connectionRemoved);
        e.controller->remove(other);
        QTRY_COMPARE_WITH_TIMEOUT(removed.count(), 1, kWaitMs);
        QVERIFY(!e.queries->hasSession(tab));
        QCOMPARE(e.queries->sessionCount(), 0);
        QVERIFY(count.count() > 0);

        // A tab that is running when it closes: nothing is left behind and nothing crashes.
        row = openTab(e);
        run(e, row, kSlowSql);
        QTest::qWait(100);
        e.tabs->closeTab(row);
        QCOMPARE(e.queries->sessionCount(), 0);
    }

    void riskyStatementsAreListedAndNothingRunsUntilConfirmed()
    {
        Env e = start();
        const int row = openTab(e);
        const QString tab = e.tabs->idOf(row);
        QueryState *s = stateOf(e, row);
        run(e, row, QStringLiteral("CREATE TABLE t(a); INSERT INTO t VALUES (1),(2)"));
        waitFor(s, QStringLiteral("done"));

        QSignalSpy asked(e.queries.get(), &QueryController::confirmationRequested);
        QSignalSpy said(e.queries.get(), &QueryController::announcement);
        run(e, row,
            QStringLiteral(
                "SELECT 1;\nDELETE FROM t;\nUPDATE t SET a = 0;\nDELETE FROM t WHERE a = 1"));
        QCOMPARE(asked.count(), 1);
        const QVariantMap request = asked.at(0).at(0).toMap();
        QCOMPARE(request.value(QStringLiteral("tabId")).toString(), tab);
        QCOMPARE(request.value(QStringLiteral("connectionName")).toString(), QStringLiteral("db"));
        QVERIFY(!request.value(QStringLiteral("production")).toBool());
        const QVariantList items = request.value(QStringLiteral("items")).toList();
        QCOMPARE(items.size(), 2); // DELETE and UPDATE without WHERE; the others are fine
        QCOMPARE(items.at(0).toMap().value(QStringLiteral("risk")).toString(),
                 QStringLiteral("DELETE without WHERE"));
        QCOMPARE(items.at(0).toMap().value(QStringLiteral("label")).toString(),
                 QStringLiteral("Statement 2 of 4, line 2"));
        QCOMPARE(items.at(1).toMap().value(QStringLiteral("risk")).toString(),
                 QStringLiteral("UPDATE without WHERE"));
        // Nothing runs, not even the harmless first statement, and nothing is announced.
        QTest::qWait(300);
        QCOMPARE(s->state(), QStringLiteral("done")); // still the earlier run
        QCOMPARE(s->messages()->count(), 2);
        QVERIFY(said.isEmpty());

        // Decline: still nothing.
        e.queries->decline(tab);
        QTest::qWait(100);
        QCOMPARE(s->messages()->count(), 2);
        e.queries->confirm(tab); // there is nothing pending any more
        QTest::qWait(100);
        QCOMPARE(s->messages()->count(), 2);
        run(e, row, QStringLiteral("SELECT count(*) FROM t"));
        waitFor(s, QStringLiteral("done"));
        QCOMPARE(s->rows(), 1);

        // Confirm: the whole plan runs.
        asked.clear();
        run(e, row, QStringLiteral("SELECT 1;\nDELETE FROM t;"));
        QCOMPARE(asked.count(), 1);
        e.queries->confirm(tab);
        waitFor(s, QStringLiteral("done"));
        QCOMPARE(s->messages()->count(), 2);
        QCOMPARE(s->affectedRows(), 2); // both rows were still there
    }

    void dropAndTruncateNeedAProductionConnection()
    {
        Env prod = start(true);
        int row = openTab(prod);
        QSignalSpy asked(prod.queries.get(), &QueryController::confirmationRequested);
        run(prod, row, QStringLiteral("DROP TABLE IF EXISTS t"));
        QCOMPARE(asked.count(), 1);
        const QVariantMap request = asked.at(0).at(0).toMap();
        QVERIFY(request.value(QStringLiteral("production")).toBool());
        QCOMPARE(request.value(QStringLiteral("items"))
                     .toList()
                     .at(0)
                     .toMap()
                     .value(QStringLiteral("risk"))
                     .toString(),
                 QStringLiteral("DROP on a production connection"));
        prod.queries->decline(prod.tabs->idOf(row));

        Env dev = start(false);
        row = openTab(dev);
        QSignalSpy askedDev(dev.queries.get(), &QueryController::confirmationRequested);
        run(dev, row, QStringLiteral("DROP TABLE IF EXISTS t"));
        waitFor(stateOf(dev, row), QStringLiteral("done"));
        QCOMPARE(askedDev.count(), 0);
    }

    void aRunWithoutAConnectionOrWithAGoneOneNeverStartsASession()
    {
        Env e = start();
        const int row = e.tabs->openTab({});
        e.tabs->setConnection(row, QString());
        QSignalSpy requested(e.tabs.get(), &EditorTabsModel::runRequested);
        const QVariantMap plan = run(e, row, QStringLiteral("SELECT 1"));
        QVERIFY(!plan.value(QStringLiteral("ok")).toBool());
        QCOMPARE(requested.count(), 0);
        QCOMPARE(e.queries->sessionCount(), 0);
    }

    // "Ask every time": the first run asks, the answer is remembered for the other tabs, and a
    // dismissed prompt ends the plan as a cancellation.
    void askEveryTimePromptsOnceThenRemembers()
    {
        Env e = start();
        const QString ask
            = addProfile(*e.controller, QStringLiteral("Ask"), PasswordMode::AskEveryTime);
        const int a = openTab(e, ask);
        const int b = openTab(e, ask);
        QSignalSpy prompt(e.queries.get(), &QueryController::passwordRequested);
        run(e, a, QStringLiteral("SELECT 1"));
        QCOMPARE(prompt.count(), 1);
        QCOMPARE(prompt.at(0).at(0).toString(), ask);
        QCOMPARE(prompt.at(0).at(1).toString(), QStringLiteral("Ask"));
        QCOMPARE(prompt.at(0).at(2).toBool(), false);
        QCOMPARE(stateOf(e, a)->state(), QStringLiteral("running")); // waiting, nothing blocked
        QCOMPARE(e.queries->sessionCount(), 0);
        e.queries->providePassword(ask, QStringLiteral("hunter2"));
        waitFor(stateOf(e, a), QStringLiteral("done"));
        run(e, b, QStringLiteral("SELECT 2")); // remembered for this run of the app
        waitFor(stateOf(e, b), QStringLiteral("done"));
        QCOMPARE(prompt.count(), 1);

        // Dismissed: "Query cancelled", not an error.
        const QString other
            = addProfile(*e.controller, QStringLiteral("Other"), PasswordMode::AskEveryTime);
        const int c = openTab(e, other);
        run(e, c, QStringLiteral("SELECT 3"));
        QCOMPARE(prompt.count(), 2);
        e.queries->cancelPassword(other);
        QCOMPARE(stateOf(e, c)->state(), QStringLiteral("cancelled"));
        QCOMPARE(e.queries->sessionCount(), 2);
    }

    // The tunnel's fingerprint check comes before the session: a changed key fails the run with
    // the explanation, an unknown one asks (dismissing it is a cancellation, not an error), and
    // cancelling the tab's run while it waits drops the question.
    void theTunnelsHostKeyIsCheckedBeforeTheSession()
    {
        Env e = start();
        const auto tunnelled = [&](const QString &name) {
            ConnectionProfile p;
            p.id = QUuid::createUuid();
            p.name = name;
            p.providerId = QStringLiteral("sqlite");
            p.values = { { QStringLiteral("file"),
                           m_dir.filePath(QStringLiteral("data-%1.db").arg(++m_files)) },
                         { QStringLiteral("ssh.enabled"), true },
                         { QStringLiteral("ssh.host"), QStringLiteral("bastion") },
                         { QStringLiteral("ssh.user"), QStringLiteral("deploy") },
                         { QStringLiteral("ssh.auth"), QStringLiteral("agent") } };
            e.controller->model()->store()->save(p);
            const QString id = p.id.toString(QUuid::WithoutBraces);
            (void)QTest::qWaitFor([&] { return e.controller->model()->indexOf(id) >= 0; }, kWaitMs);
            return id;
        };
        const auto lastText = [](QueryState *state) {
            QueryMessagesModel *m = state->messages();
            return m->data(m->index(m->count() - 1), QueryMessagesModel::TextRole).toString();
        };
        ConnectionPreflight *pre = e.controller->preflight();
        QSignalSpy asked(pre, &ConnectionPreflight::hostKeyRequested);

        {
            FakeChecker changed(*pre, HostKeyStatus::Mismatch);
            const int row = openTab(e, tunnelled(QStringLiteral("Changed")));
            run(e, row, QStringLiteral("SELECT 1"));
            waitFor(stateOf(e, row), QStringLiteral("failed"));
            QVERIFY(e.queries->sessionCount() == 0);
            QVERIFY(lastText(stateOf(e, row)).contains(QStringLiteral("host key has changed")));
        }
        {
            FakeChecker unknown(*pre, HostKeyStatus::Unknown);
            const int dismissed = openTab(e, tunnelled(QStringLiteral("Dismissed")));
            run(e, dismissed, QStringLiteral("SELECT 1"));
            QTRY_COMPARE_WITH_TIMEOUT(asked.count(), 1, kWaitMs);
            QCOMPARE(stateOf(e, dismissed)->state(), QStringLiteral("running")); // waiting
            pre->cancelHostKey();
            QCOMPARE(stateOf(e, dismissed)->state(), QStringLiteral("cancelled"));

            const int cancelled = openTab(e, tunnelled(QStringLiteral("Cancelled")));
            run(e, cancelled, QStringLiteral("SELECT 1"));
            QTRY_COMPARE_WITH_TIMEOUT(asked.count(), 2, kWaitMs);
            e.queries->cancel(e.tabs->idOf(cancelled));
            QCOMPARE(stateOf(e, cancelled)->state(), QStringLiteral("cancelled"));
            pre->trustHostKey(true); // nobody is waiting any more
            QCOMPARE(stateOf(e, cancelled)->state(), QStringLiteral("cancelled"));

            // Trusted: the run goes on to create the session, which the registry refuses (SQLite
            // has no tunnel), with an ordinary error and no second question.
            const int trusted = openTab(e, tunnelled(QStringLiteral("Trusted")));
            run(e, trusted, QStringLiteral("SELECT 1"));
            QTRY_COMPARE_WITH_TIMEOUT(asked.count(), 3, kWaitMs);
            pre->trustHostKey(false);
            waitFor(stateOf(e, trusted), QStringLiteral("failed"));
            QVERIFY(!lastText(stateOf(e, trusted)).contains(QStringLiteral("host key")));
            QCOMPARE(asked.count(), 3);
        }
    }

    // ---- the grid's rows (H1.7) ----------------------------------------------------------------

    static QString cell(ResultTableModel *m, int row, int column)
    {
        return m->data(m->index(row, column), Qt::DisplayRole).toString();
    }

    static QString tableOf(int rows)
    {
        return QStringLiteral("CREATE TABLE t(a);"
                              "WITH RECURSIVE c(x) AS (SELECT 1 UNION ALL SELECT x+1 FROM c WHERE "
                              "x < %1) INSERT INTO t SELECT x FROM c;")
            .arg(rows);
    }

    // Run all: the grid shows the last statement that returned columns; loadMore and Fetch all
    // read the rest, and the status bar follows the rows.
    void theGridShowsTheLastResultAndReadsTheRest()
    {
        Env e = start();
        const int row = openTab(e);
        QueryState *s = stateOf(e, row);
        run(e, row,
            tableOf(1200) + QStringLiteral("SELECT 'first' AS f; SELECT a, a * 2 AS b FROM t"));
        waitFor(s, QStringLiteral("done"));
        // One result per statement with columns; the last is in front.
        QCOMPARE(s->sets()->count(), 4);
        QCOMPARE(s->currentResult(), 3);
        ResultTableModel *m = s->results();
        QAbstractItemModelTester tester(m, QAbstractItemModelTester::FailureReportingMode::Fatal);
        QAbstractItemModelTester sets(s->sets(),
                                      QAbstractItemModelTester::FailureReportingMode::Fatal);
        s->setCurrentResult(2);
        QCOMPARE(s->results()->columnName(0), QStringLiteral("f"));
        QCOMPARE(s->results()->rows(), 1);
        s->setCurrentResult(0);
        QCOMPARE(s->currentKind(), QStringLiteral("message"));
        QCOMPARE(s->results()->columns(), 0);
        s->setCurrentResult(3);
        QCOMPARE(m->columns(), 2);
        QCOMPARE(m->columnName(1), QStringLiteral("b"));
        QCOMPARE(m->rows(), 500); // the first page
        QVERIFY(m->moreAvailable());
        QVERIFY(!m->truncated());
        QCOMPARE(cell(m, 499, 1), QStringLiteral("1000"));
        QVERIFY(s->statusText().startsWith(QStringLiteral("500+ rows · ")));
        QCOMPARE(s->messages()->count(), 4); // each statement is still summarised in Messages

        m->loadMore(); // what the view does near the end
        QTRY_COMPARE_WITH_TIMEOUT(m->rows(), 1000, kWaitMs);
        m->fetchAll();
        QTRY_COMPARE_WITH_TIMEOUT(m->rows(), 1200, kWaitMs);
        QTRY_VERIFY_WITH_TIMEOUT(!m->moreAvailable() && !m->fetchingAll(), kWaitMs);
        QCOMPARE(cell(m, 1199, 0), QStringLiteral("1200"));
        QVERIFY(s->atEnd());
        QVERIFY2(s->statusText().startsWith(QStringLiteral("1200 rows · ")),
                 qPrintable(s->statusText()));
        QCOMPARE(s->state(), QStringLiteral("done")); // a fetch is not a new run

        // A new plan clears it, and a statement without columns leaves the grid empty.
        run(e, row, QStringLiteral("SELECT 1 AS one, 2 AS two, 3 AS three"));
        waitFor(s, QStringLiteral("done"));
        m = s->results(); // the extra results went with the old run
        QCOMPARE(m->columns(), 3);
        QCOMPARE(m->rows(), 1);
        QVERIFY(!m->moreAvailable());
        run(e, row, QStringLiteral("DELETE FROM t WHERE a = 0"));
        waitFor(s, QStringLiteral("done"));
        QCOMPARE(m->columns(), 0);
        QCOMPARE(m->rows(), 0);
    }

    // The result is cut when a later statement takes the session: the grid says so.
    void aLaterStatementWithoutColumnsKeepsTheRowsButNotTheStream()
    {
        Env e = start();
        const int row = openTab(e);
        QueryState *s = stateOf(e, row);
        ResultTableModel *m = s->results();
        run(e, row, tableOf(800));
        waitFor(s, QStringLiteral("done"));
        run(e, row, QStringLiteral("SELECT a FROM t; INSERT INTO t VALUES (0)"));
        waitFor(s, QStringLiteral("done"));
        QCOMPARE(m->columns(), 1);
        QCOMPARE(m->rows(), 500);
        QVERIFY(!m->moreAvailable());
        QVERIFY(m->truncated());
        m->loadMore(); // nothing to read from any more
        QTest::qWait(100);
        QCOMPARE(m->rows(), 500);
        QCOMPARE(s->affectedRows(), 1);
    }

    // A new plan while "Fetch all" runs: the old rows and the interrupted fetch leave nothing
    // behind.
    void aNewPlanDuringFetchAllStartsClean()
    {
        Env e = start();
        const int row = openTab(e);
        QueryState *s = stateOf(e, row);
        ResultTableModel *m = s->results();
        QAbstractItemModelTester tester(m, QAbstractItemModelTester::FailureReportingMode::Fatal);
        run(e, row, tableOf(30000) + QStringLiteral("SELECT a FROM t"));
        waitFor(s, QStringLiteral("done"));
        m->fetchAll();
        QTest::qWait(20);
        run(e, row, QStringLiteral("SELECT 41 + 1 AS answer"));
        waitFor(s, QStringLiteral("done"));
        QTest::qWait(300);
        QCOMPARE(m->columns(), 1);
        QCOMPARE(m->columnName(0), QStringLiteral("answer"));
        QCOMPARE(m->rows(), 1);
        QVERIFY(!m->fetchingAll());
        QVERIFY(!m->moreAvailable());
        QCOMPARE(s->rows(), 1);
        QCOMPARE(s->state(), QStringLiteral("done"));
    }

    void theConnectionChangeClearsTheGrid()
    {
        Env e = start();
        const QString other = addConnection(*e.controller, QStringLiteral("other"));
        const int row = openTab(e);
        QueryState *s = stateOf(e, row);
        run(e, row, QStringLiteral("SELECT 1 AS one"));
        waitFor(s, QStringLiteral("done"));
        QCOMPARE(s->results()->rows(), 1);
        e.tabs->setConnection(row, other);
        QCOMPARE(s->results()->columns(), 0);
        QCOMPARE(s->results()->rows(), 0);
    }

    // "Saved": the password comes from the keychain backend, which here is a stub.
    void aSavedPasswordComesFromTheKeychain()
    {
        Env e = start();
        ConnectionController *c = e.controller.get();
        CredentialBackend backend;
        backend.read = [c](QUuid id) {
            QMetaObject::invokeMethod(
                c, [c, id] { c->onPasswordRead(id, QStringLiteral("secret")); },
                Qt::QueuedConnection);
        };
        backend.write = [](QUuid, const QString &) {};
        backend.remove = [](QUuid) {};
        backend.forget = [](QUuid) {};
        c->setCredentialBackend(backend);
        const QString saved = addProfile(*c, QStringLiteral("Saved"), PasswordMode::Saved);
        const int row = openTab(e, saved);
        run(e, row, QStringLiteral("SELECT 1"));
        QCOMPARE(stateOf(e, row)->state(), QStringLiteral("running"));
        waitFor(stateOf(e, row), QStringLiteral("done"));
        QVERIFY(e.queries->hasSession(e.tabs->idOf(row)));

        // A keychain failure is an error in the Messages, and cancelling while it waits works.
        backend.read = [c](QUuid id) {
            QMetaObject::invokeMethod(
                c,
                [c, id] {
                    c->onCredentialFailed(
                        id,
                        Error {
                            ErrorKind::Unsupported, QStringLiteral("No keychain."), {}, {}, {} });
                },
                Qt::QueuedConnection);
        };
        c->setCredentialBackend(backend);
        const int second = openTab(e, saved);
        run(e, second, QStringLiteral("SELECT 1"));
        waitFor(stateOf(e, second), QStringLiteral("failed"));
        QCOMPARE(stateOf(e, second)->messages()->count(), 1);
        QCOMPARE(e.queries->sessionCount(), 1);
    }

    // H4: one history entry per statement that ends in success or in an error.
    void historyRecordsEachStatement()
    {
        Env e = start();
        auto history = attachHistory(e);
        const int row = openTab(e);
        QueryState *s = stateOf(e, row);
        run(e, row,
            QStringLiteral("CREATE TABLE t(a); INSERT INTO t VALUES (1),(2); SELECT a FROM t;"
                           " SELECT * FROM nope; SELECT 99"));
        waitFor(s, QStringLiteral("failed"));
        list(*history);
        // Newest first: the error, then the three that worked; the last statement never ran.
        QCOMPARE(history->count(), 4);
        QCOMPARE(field(*history, 0, HistoryModel::SqlRole), QStringLiteral("SELECT * FROM nope"));
        QVERIFY(!history->data(history->index(0), HistoryModel::SuccessRole).toBool());
        QVERIFY(!field(*history, 0, HistoryModel::ErrorMessageRole).isEmpty());
        QVERIFY(field(*history, 0, HistoryModel::DetailRole).startsWith(QStringLiteral("Failed")));
        QCOMPARE(field(*history, 1, HistoryModel::SqlRole), QStringLiteral("SELECT a FROM t"));
        QVERIFY(history->data(history->index(1), HistoryModel::SuccessRole).toBool());
        QVERIFY(field(*history, 1, HistoryModel::DetailRole).endsWith(QStringLiteral("2 rows")));
        QVERIFY(field(*history, 2, HistoryModel::DetailRole).endsWith(QStringLiteral("2 rows")));
        QCOMPARE(field(*history, 3, HistoryModel::SqlRole), QStringLiteral("CREATE TABLE t(a)"));
        QCOMPARE(field(*history, 0, HistoryModel::ConnectionNameRole), QStringLiteral("db"));
        QCOMPARE(field(*history, 0, HistoryModel::ConnectionIdRole), e.connection);
    }

    // A cancelled statement is not history.
    void historyIgnoresCancelled()
    {
        Env e = start();
        auto history = attachHistory(e);
        const int row = openTab(e);
        QueryState *s = stateOf(e, row);
        run(e, row, kSlowSql);
        QTest::qWait(300);
        e.queries->cancel(e.tabs->idOf(row));
        waitFor(s, QStringLiteral("cancelled"));
        run(e, row, QStringLiteral("SELECT 1"));
        waitFor(s, QStringLiteral("done"));
        list(*history);
        QCOMPARE(history->count(), 1);
        QCOMPARE(field(*history, 0, HistoryModel::SqlRole), QStringLiteral("SELECT 1"));
    }

    // recordHistory = false: nothing is written, and the app does not repeat the rule.
    void historyRespectsTheConnectionSetting()
    {
        Env e = start();
        auto history = attachHistory(e);
        const QString quiet = addConnection(*e.controller, QStringLiteral("quiet"), false, false);
        QVERIFY(!quiet.isEmpty());
        const int row = openTab(e, quiet);
        run(e, row, QStringLiteral("SELECT 1; SELECT * FROM nope"));
        waitFor(stateOf(e, row), QStringLiteral("failed"));
        const int other = openTab(e); // the recording connection still records
        run(e, other, QStringLiteral("SELECT 2"));
        waitFor(stateOf(e, other), QStringLiteral("done"));
        list(*history);
        QCOMPARE(history->count(), 1);
        QCOMPARE(field(*history, 0, HistoryModel::SqlRole), QStringLiteral("SELECT 2"));
    }

    // H26: the values are asked for once, before anything runs, and remembered by the tab.
    void variablesAreAskedForAndRun()
    {
        Env e = start();
        auto history = attachHistory(e);
        const int row = openTab(e);
        const QString tab = e.tabs->idOf(row);
        QueryState *s = stateOf(e, row);
        QSignalSpy asked(e.queries.get(), &QueryController::variablesRequested);
        const QString insert = QStringLiteral("INSERT INTO t VALUES (:id, ${name}, ':id') -- :no");
        const QString select
            = QStringLiteral("SELECT name, raw, typeof(id) FROM t WHERE id = :id AND name = :name");
        run(e, row,
            QStringLiteral("CREATE TABLE t(id, name, raw); ") + insert + QStringLiteral("\n; ")
                + select);
        QCOMPARE(asked.count(), 1);
        QCOMPARE(s->state(), QStringLiteral("idle")); // nothing runs yet
        QCOMPARE(variablesOf(asked, 0),
                 (QVariantList { QVariantMap { { QStringLiteral("name"), QStringLiteral("id") },
                                               { QStringLiteral("value"), QString() } },
                                 QVariantMap { { QStringLiteral("name"), QStringLiteral("name") },
                                               { QStringLiteral("value"), QString() } } }));

        e.queries->provideVariables(tab,
                                    { { QStringLiteral("id"), QStringLiteral("7") },
                                      { QStringLiteral("name"), QStringLiteral("O'Hara; --") } });
        waitFor(s, QStringLiteral("done"));
        QCOMPARE(s->rows(), 1);
        const auto cell = [&](int column) {
            return s->results()->data(s->results()->index(0, column)).toString();
        };
        QCOMPARE(cell(0), QStringLiteral("O'Hara; --"));
        QCOMPARE(cell(1), QStringLiteral(":id")); // inside a string: not a variable
        QCOMPARE(cell(2), QStringLiteral("integer"));

        list(*history);
        QCOMPARE(history->count(), 3);
        QCOMPARE(field(*history, 0, HistoryModel::SqlRole), select);
        QVERIFY(field(*history, 1, HistoryModel::SqlRole).startsWith(insert));

        // The tab offers what was typed; another tab does not.
        run(e, row, select);
        QCOMPARE(variablesOf(asked, 1).value(1).toMap().value(QStringLiteral("value")).toString(),
                 QStringLiteral("O'Hara; --"));
        run(e, openTab(e), select);
        QCOMPARE(variablesOf(asked, 2).value(1).toMap().value(QStringLiteral("value")).toString(),
                 QString());
    }

    void decliningTheVariablesRunsNothing()
    {
        Env e = start();
        const int row = openTab(e);
        const QString tab = e.tabs->idOf(row);
        QSignalSpy said(e.queries.get(), &QueryController::announcement);
        run(e, row, QStringLiteral("CREATE TABLE t(a); SELECT :x"));
        e.queries->declineVariables(tab);
        QCOMPARE(said.last().at(0).toString(), QStringLiteral("Cancelled. Nothing was run."));
        e.queries->provideVariables(tab, { { QStringLiteral("x"), QStringLiteral("1") } });
        QCOMPARE(stateOf(e, row)->state(), QStringLiteral("idle"));
        QCOMPARE(e.queries->sessionCount(), 0);
        // Without variables nothing is asked.
        QSignalSpy asked(e.queries.get(), &QueryController::variablesRequested);
        run(e, row, QStringLiteral("CREATE TABLE t(a); SELECT ':x' -- :y"));
        waitFor(stateOf(e, row), QStringLiteral("done"));
        QCOMPARE(asked.count(), 0);
    }

    void variableValuesKeepTheirType_data()
    {
        QTest::addColumn<QString>("text");
        QTest::addColumn<QString>("expected"); // typeof|quote of SQLite
        const auto row = [](const char *name, const char *text, const char *expected) {
            QTest::newRow(name) << QString::fromUtf8(text) << QString::fromUtf8(expected);
        };
        row("integer", "42", "integer|42");
        row("negative", "-5", "integer|-5");
        row("decimal", "0.5", "real|0.5");
        row("null", "null", "null|NULL");
        row("true", "TRUE", "integer|1");
        row("text", "a b", "text|'a b'");
        row("empty", "", "text|''");
        row("leading zeros", "007", "text|'007'");
        row("quoted", "'42'", "text|'42'");
        row("quote inside quotes", "'it''s'", "text|'it''s'");
        row("too long", "12345678901234567890", "text|'12345678901234567890'");
    }

    // The same with driver parameters (SELECT) and with literals (DDL, which takes none).
    void variableValuesKeepTheirType()
    {
        QFETCH(QString, text);
        QFETCH(QString, expected);
        Env e = start();
        const int row = openTab(e);
        QueryState *s = stateOf(e, row);
        run(e, row,
            QStringLiteral("CREATE VIEW v AS SELECT :x AS x; "
                           "SELECT typeof(x) || '|' || quote(x) FROM (SELECT :x AS x) "
                           "UNION ALL SELECT typeof(x) || '|' || quote(x) FROM v"));
        e.queries->provideVariables(e.tabs->idOf(row), { { QStringLiteral("x"), text } });
        waitFor(s, QStringLiteral("done"));
        QCOMPARE(s->rows(), 2);
        for (int i = 0; i < 2; ++i)
            QCOMPARE(s->results()->data(s->results()->index(i, 0)).toString(), expected);
    }

    void safetyChecksTheResolvedStatement()
    {
        Env e = start();
        const int row = openTab(e);
        const QString tab = e.tabs->idOf(row);
        QSignalSpy confirm(e.queries.get(), &QueryController::confirmationRequested);
        run(e, row, QStringLiteral("CREATE TABLE t(a); UPDATE t SET a = :x"));
        QCOMPARE(confirm.count(), 0); // the values come first
        // A WHERE in the value is a value, not a clause.
        e.queries->provideVariables(tab,
                                    { { QStringLiteral("x"), QStringLiteral("1 WHERE 1=1") } });
        QCOMPARE(confirm.count(), 1);
        const QVariantList items
            = confirm.at(0).at(0).toMap().value(QStringLiteral("items")).toList();
        QCOMPARE(items.value(0).toMap().value(QStringLiteral("sql")).toString(),
                 QStringLiteral("UPDATE t SET a = ?"));
        QCOMPARE(e.queries->sessionCount(), 0);
        e.queries->confirm(tab);
        waitFor(stateOf(e, row), QStringLiteral("done"));
    }

    void errorPositionWithVariables_data()
    {
        QTest::addColumn<QString>("sql");
        QTest::addColumn<QString>("value");
        QTest::addColumn<QString>("marked");
        const auto row
            = [](const char *name, const char *sql, const char *value, const char *marked) {
                  QTest::newRow(name) << QString::fromUtf8(sql) << QString::fromUtf8(value)
                                      << QString::fromUtf8(marked);
              };
        // Parameters are shorter than their variables; the literals of a DDL, longer.
        row("parameters", "SELECT 1;\nSELECT :first, ${second} frm wrong", "1", "wrong");
        row("literals", "SELECT 1;\nCREATE VIEW v AS SELECT :a, ${b} AS b WHERE nope wrong",
            "a long text value", "wrong");
        row("on the variable", "SELECT 1;\nDROP TABLE :name", "12", ":name");
        row("before the variable", "SELECT 1;\nSELECT * wrong t WHERE a = :a", "1", "wrong");
    }

    void errorPositionWithVariables()
    {
        QFETCH(QString, sql);
        QFETCH(QString, value);
        QFETCH(QString, marked);
        Env e = start();
        const int row = openTab(e);
        QueryState *s = stateOf(e, row);
        QSignalSpy asked(e.queries.get(), &QueryController::variablesRequested);
        run(e, row, sql);
        QVariantMap values;
        const QVariantList variables = variablesOf(asked, 0);
        for (const QVariant &v : variables)
            values.insert(v.toMap().value(QStringLiteral("name")).toString(), value);
        e.queries->provideVariables(e.tabs->idOf(row), values);
        waitFor(s, QStringLiteral("failed"));
        QCOMPARE(sql.mid(s->errorOffset(), s->errorLength()), marked);
        QCOMPARE(s->errorLine(), 2);
    }

    // Without a HistoryModel nothing breaks.
    void runsWithoutHistory()
    {
        Env e = start();
        const int row = openTab(e);
        run(e, row, QStringLiteral("SELECT 1"));
        waitFor(stateOf(e, row), QStringLiteral("done"));
    }
};

QTEST_MAIN(TstQueryController)
#include "tst_query_controller.moc"
