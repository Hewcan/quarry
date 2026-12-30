#include "ui/connection_controller.h"
#include "ui/schema_tree_model.h"
#include "ui/sessions_controller.h"

#include <quarry/own_sessions.h>

#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

#include <memory>

using namespace quarry;
using namespace quarry::ui;

namespace {
constexpr int kWaitMs = 10000;
}

// The session manager (H32): what the list says, and above all what terminate() refuses: the own
// session, a production connection without its exact name, an id that is not in the list. FakeDB
// (tests/app/fake_explain) has the sessions 1 (own), 2, 3 (blocked by 2), 8 and 9. The statements
// of the real engines are covered by the conformance suite.
class TstSessionsController : public QObject
{
    Q_OBJECT

private:
    struct Env
    {
        std::unique_ptr<ConnectionController> connections;
        std::unique_ptr<SessionsController> sessions;
        QString id;
    };

    QTemporaryDir m_dir;
    int m_files = 0;

    Env start(bool production = false, const QString &user = {}, bool connected = true)
    {
        Env e;
        e.connections = std::make_unique<ConnectionController>();
        ConnectionController &c = *e.connections;
        c.setDatabasePath(m_dir.filePath(QStringLiteral("quarry-%1.db").arg(++m_files)));
        c.registry().setAllowedDrivers({ QStringLiteral("fake_explain") });
        c.setProviderDirectory(QStringLiteral(QUARRY_FAKE_PLUGIN_DIR));
        c.loadProvidersNow();
        c.start();
        [&] { QTRY_VERIFY_WITH_TIMEOUT(!c.model()->loading(), kWaitMs); }();
        ConnectionProfile p;
        p.id = QUuid::createUuid();
        p.name = QStringLiteral("Shop");
        p.providerId = QStringLiteral("fake_explain");
        p.passwordMode = PasswordMode::None;
        p.production = production;
        p.values.insert(QStringLiteral("user"), user);
        c.model()->store()->save(p);
        e.id = p.id.toString(QUuid::WithoutBraces);
        [&] { QTRY_VERIFY_WITH_TIMEOUT(c.model()->indexOf(e.id) >= 0, kWaitMs); }();
        if (connected) {
            (void)c.tree()->ensureSession(e.id);
            [&] { QTRY_VERIFY_WITH_TIMEOUT(c.tree()->isConnected(e.id), kWaitMs); }();
        }
        e.sessions = std::make_unique<SessionsController>();
        e.sessions->setConnections(e.connections.get());
        return e;
    }

    static void open(Env &e)
    {
        e.sessions->open(e.id);
        QTRY_VERIFY_WITH_TIMEOUT(!e.sessions->busy(), kWaitMs);
    }

    static QStringList ids(const Env &e)
    {
        QStringList out;
        for (const QVariant &row : e.sessions->sessions())
            out << row.toMap().value(QStringLiteral("id")).toString();
        return out;
    }

    static QString cell(const Env &e, int row, const char *key)
    {
        return e.sessions->sessions().value(row).toMap().value(QLatin1String(key)).toString();
    }

private slots:
    void availableOnlyWhenConnected()
    {
        Env e = start(false, {}, false);
        QVERIFY(!e.sessions->available(e.id));
        QVERIFY(!e.sessions->available(QString()));
        (void)e.connections->tree()->ensureSession(e.id);
        QTRY_VERIFY_WITH_TIMEOUT(e.sessions->available(e.id), kWaitMs);
    }

    void listsTheSessions()
    {
        Env e = start();
        QSignalSpy said(e.sessions.get(), &SessionsController::announcement);
        open(e);
        QCOMPARE(ids(e), QStringList({ "1", "2", "3", "8", "9" }));
        QCOMPARE(e.sessions->connectionName(), QStringLiteral("Shop"));
        QCOMPARE(cell(e, 0, "own"), QStringLiteral("true"));
        QCOMPARE(cell(e, 1, "own"), QStringLiteral("false"));
        QCOMPARE(cell(e, 1, "user"), QStringLiteral("ann"));
        QCOMPARE(cell(e, 1, "database"), QStringLiteral("shop"));
        QCOMPARE(cell(e, 1, "client"), QStringLiteral("10.0.0.2"));
        QCOMPARE(cell(e, 1, "application"), QStringLiteral("psql"));
        QCOMPARE(cell(e, 1, "state"), QStringLiteral("active"));
        QCOMPARE(cell(e, 1, "query"), QStringLiteral("SELECT 2"));
        QCOMPARE(cell(e, 1, "blockedBy"), QString());
        QCOMPARE(cell(e, 2, "blockedBy"), QStringLiteral("2"));
        QCOMPARE(cell(e, 0, "duration"), QStringLiteral("40 s"));
        QCOMPARE(cell(e, 1, "duration"), QStringLiteral("1 min 20 s"));
        QVERIFY(!e.sessions->limited());
        QVERIFY(!e.sessions->truncated());
        QVERIFY(e.sessions->errorMessage().isEmpty());
        QCOMPARE(said.size(), 1);
        QVERIFY(said.at(0).at(0).toString().contains(QStringLiteral("blocked")));
    }

    // The account cannot run the first statement: the basic one is used, and said.
    void fallsBackToTheBasicList()
    {
        Env e = start(false, QStringLiteral("limited"));
        open(e);
        QCOMPARE(e.sessions->sessions().size(), 5);
        QCOMPARE(cell(e, 1, "query"), QString());
        QVERIFY(e.sessions->limited());
        QVERIFY(e.sessions->errorMessage().isEmpty());
    }

    void terminateEndsOnlyThatSession()
    {
        Env e = start();
        open(e);
        QSignalSpy said(e.sessions.get(), &SessionsController::announcement);
        QVERIFY(e.sessions->terminate(QStringLiteral("2"), {}));
        QVERIFY(e.sessions->busy());
        QVERIFY(!e.sessions->terminate(QStringLiteral("3"), {})); // one at a time
        QTRY_COMPARE_WITH_TIMEOUT(ids(e), QStringList({ "1", "3", "8", "9" }), kWaitMs);
        QCOMPARE(said.at(0).at(0).toString(), QStringLiteral("Session 2 was terminated."));

        // It ended by itself between the list and the click.
        said.clear();
        QTRY_VERIFY_WITH_TIMEOUT(!e.sessions->busy(), kWaitMs);
        QVERIFY(e.sessions->terminate(QStringLiteral("8"), {}));
        QTRY_VERIFY_WITH_TIMEOUT(!said.isEmpty(), kWaitMs);
        QCOMPARE(said.at(0).at(0).toString(), QStringLiteral("Session 8 had already ended."));
    }

    void terminateRefusesTheOwnSessionAndUnknownIds()
    {
        Env e = start();
        QVERIFY(!e.sessions->terminate(QStringLiteral("2"), {})); // closed
        open(e);
        QVERIFY(!e.sessions->terminate(QStringLiteral("1"), {}));
        QVERIFY(!e.sessions->terminate(QStringLiteral("77"), {}));
        QVERIFY(!e.sessions->terminate(QString(), {}));
        QVERIFY(!e.sessions->busy());
    }

    // Query tabs and the rest of the app's connections, not only the one that lists.
    void terminateRefusesEverySessionOfTheApp()
    {
        Env e = start(false, QStringLiteral("tracked"));
        open(e);
        QCOMPARE(cell(e, 1, "own"), QStringLiteral("true"));
        QCOMPARE(cell(e, 2, "own"), QStringLiteral("false"));
        QVERIFY(!e.sessions->terminate(QStringLiteral("2"), {}));
        QVERIFY(!e.sessions->busy());

        const QString provider = QStringLiteral("fake_explain");
        QVERIFY(isOwnSession(provider, QStringLiteral("2"), QStringLiteral("s2")));
        QVERIFY(isOwnSession(provider, QStringLiteral("2"), QString()));
        QVERIFY(!isOwnSession(provider, QStringLiteral("2"), QStringLiteral("other server")));
        QVERIFY(!isOwnSession(QStringLiteral("mysql"), QStringLiteral("2"), QStringLiteral("s2")));
        e.connections->tree()->disconnectConnection(e.id);
        QTRY_VERIFY_WITH_TIMEOUT(!isOwnSession(provider, QStringLiteral("2"), QString()), kWaitMs);
    }

    void productionNeedsTheExactName()
    {
        Env e = start(true);
        open(e);
        QVERIFY(e.sessions->production());
        for (const char *name : { "", "shop", "Shop ", "Sho" })
            QVERIFY(!e.sessions->terminate(QStringLiteral("2"), QString::fromLatin1(name)));
        QVERIFY(!e.sessions->busy());
        e.sessions->refresh();
        QTRY_VERIFY_WITH_TIMEOUT(!e.sessions->busy(), kWaitMs);
        QCOMPARE(e.sessions->sessions().size(), 5);
        QVERIFY(!e.sessions->terminate(QStringLiteral("1"), QStringLiteral("Shop"))); // own
        QVERIFY(e.sessions->terminate(QStringLiteral("2"), QStringLiteral("Shop")));
        QTRY_COMPARE_WITH_TIMEOUT(e.sessions->sessions().size(), 4, kWaitMs);
    }

    void aFailedTerminateKeepsTheListAndSaysWhy()
    {
        Env e = start();
        open(e);
        QSignalSpy said(e.sessions.get(), &SessionsController::announcement);
        QVERIFY(e.sessions->terminate(QStringLiteral("9"), {}));
        QTRY_VERIFY_WITH_TIMEOUT(!e.sessions->busy(), kWaitMs);
        QCOMPARE(e.sessions->errorTitle(), QStringLiteral("Session 9 was not terminated"));
        QCOMPARE(e.sessions->errorDetail(), QStringLiteral("permission denied"));
        QCOMPARE(e.sessions->sessions().size(), 5);
        QCOMPARE(said.at(0).at(1).toBool(), true);
        e.sessions->refresh();
        QTRY_VERIFY_WITH_TIMEOUT(!e.sessions->busy(), kWaitMs);
        QVERIFY(e.sessions->errorMessage().isEmpty());
    }

    // The dialog closed while a session was being ended: it still ends, and nothing is read again.
    void closingWhileTerminating()
    {
        Env e = start();
        open(e);
        QSignalSpy said(e.sessions.get(), &SessionsController::announcement);
        QVERIFY(e.sessions->terminate(QStringLiteral("2"), {}));
        e.sessions->close();
        QTRY_COMPARE_WITH_TIMEOUT(said.size(), 1, kWaitMs);
        QCOMPARE(said.at(0).at(0).toString(), QStringLiteral("Session 2 was terminated."));
        QVERIFY(!e.sessions->busy());
        QVERIFY(e.sessions->sessions().isEmpty());
    }

    void aClosedConnectionIsAPlainError()
    {
        Env e = start();
        open(e);
        e.connections->tree()->disconnectConnection(e.id);
        e.sessions->refresh();
        QTRY_VERIFY_WITH_TIMEOUT(!e.sessions->busy(), kWaitMs);
        QVERIFY(!e.sessions->errorMessage().isEmpty());
        // And closed in the middle of a read: it never stays busy.
        (void)e.connections->tree()->ensureSession(e.id);
        QTRY_VERIFY_WITH_TIMEOUT(e.connections->tree()->isConnected(e.id), kWaitMs);
        e.sessions->refresh();
        e.connections->tree()->disconnectConnection(e.id);
        QTRY_VERIFY_WITH_TIMEOUT(!e.sessions->busy(), kWaitMs);
    }

    // At exit the connections (and their sessions) can go first, in the middle of a read.
    void survivesTheConnectionsGoingFirst()
    {
        Env e = start();
        e.sessions->open(e.id);
        e.connections.reset();
        QCOMPARE(e.sessions->connectionName(), QString());
        QVERIFY(!e.sessions->available(e.id));
        QTRY_VERIFY_WITH_TIMEOUT(!e.sessions->busy(), kWaitMs);
    }
};

QTEST_MAIN(TstSessionsController)

#include "tst_sessions_controller.moc"
