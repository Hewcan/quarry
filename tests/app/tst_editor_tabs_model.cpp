#include "ui/connection_controller.h"
#include "ui/editor_tabs_model.h"

#include <quarry/editor_tab_store.h>

#include <QAbstractItemModelTester>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

#include <memory>

using namespace quarry;
using namespace quarry::ui;

namespace {

constexpr int kLoadMs = 10000;

} // namespace

// The editor tabs (H1.5) over the real EditorTabStore in a temporary quarry.db and the real SQLite
// plugin: the Mod+T rules, titles, persistence with the debounce, and the statement logic.
class TstEditorTabsModel : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir m_dir;
    int m_files = 0;
    QString m_db;

    // A fresh quarry.db with a started ConnectionController on it.
    std::unique_ptr<ConnectionController> startController()
    {
        m_db = m_dir.filePath(QStringLiteral("quarry-%1.db").arg(++m_files));
        auto c = std::make_unique<ConnectionController>();
        c->setDatabasePath(m_db);
        c->setProviderDirectory(QStringLiteral(QUARRY_PLUGIN_DIR));
        c->loadProvidersNow();
        c->start();
        [&] { QTRY_VERIFY_WITH_TIMEOUT(!c->model()->loading(), kLoadMs); }();
        return c;
    }

    QString addConnection(ConnectionController &c, const QString &name)
    {
        const QString file = m_dir.filePath(QStringLiteral("data-%1.db").arg(++m_files));
        c.prepare(QString());
        c.form()->setValue(0, file);
        QSignalSpy saved(&c, &ConnectionController::connectionSaved);
        const bool ok = c.save({ { QStringLiteral("id"), QString() },
                                 { QStringLiteral("providerId"), QStringLiteral("sqlite") },
                                 { QStringLiteral("name"), name },
                                 { QStringLiteral("colorIndex"), 2 },
                                 { QStringLiteral("production"), false },
                                 { QStringLiteral("passwordMode"), 1 } });
        if (!ok || !saved.wait(kLoadMs))
            return {};
        return saved.at(0).at(0).toString();
    }

    // A model on the current quarry.db, started and loaded.
    std::unique_ptr<EditorTabsModel> startModel(ConnectionController &c, int saveDelay = 30)
    {
        auto m = std::make_unique<EditorTabsModel>();
        m->setDatabasePath(m_db);
        m->setConnections(&c);
        m->setSaveDelay(saveDelay);
        m->setSplitDelay(20);
        m->start();
        [&] { QTRY_VERIFY_WITH_TIMEOUT(m->loaded(), kLoadMs); }();
        return m;
    }

    // What quarry.db holds, read by a second store.
    QList<EditorTab> stored()
    {
        EditorTabStore store(m_db);
        QSignalSpy loaded(&store, &EditorTabStore::loaded);
        QSignalSpy failed(&store, &EditorTabStore::failed);
        store.load();
        // A read can lose against the writer of the model under test. Waiting only for `loaded`
        // then used up the whole timeout of the caller's QTRY, which could not try again.
        if (!QTest::qWaitFor([&] { return !loaded.isEmpty() || !failed.isEmpty(); }, kLoadMs))
            return {};
        if (loaded.isEmpty()) {
            qWarning() << "stored():" << failed.at(0).at(0).value<quarry::Error>().detail;
            return {};
        }
        return qvariant_cast<QList<EditorTab>>(loaded.at(0).at(0));
    }

    static QString idOf(const QUuid &id) { return id.toString(QUuid::WithoutBraces); }

    struct Env
    {
        std::unique_ptr<ConnectionController> controller;
        std::unique_ptr<EditorTabsModel> model;
    };

    Env sqliteTab(const QString &text)
    {
        Env e;
        e.controller = startController();
        const QString conn = addConnection(*e.controller, QStringLiteral("sqlite"));
        e.model = startModel(*e.controller, 60000);
        e.model->openTab(conn);
        e.model->setText(0, text);
        return e;
    }

    static int indexAt(EditorTabsModel &m, qsizetype pos)
    {
        return m.statementAt(0, static_cast<int>(pos)).value(QStringLiteral("index")).toInt();
    }

private slots:
    void movedAndRenamedTabsStayThatWayAfterARestart()
    {
        auto c = startController();
        auto m = startModel(*c);
        QAbstractItemModelTester tester(m.get(),
                                        QAbstractItemModelTester::FailureReportingMode::Fatal);
        for (int i = 0; i < 3; ++i)
            m->openTab(QString());
        const QString first = m->idOf(0);
        m->setCurrentIndex(0);
        m->moveTab(0, 2);
        QCOMPARE(m->idOf(2), first);
        QCOMPARE(m->currentIndex(), 2); // the current tab follows its move
        m->renameTab(2, QStringLiteral("  Report  "));
        m->renameTab(2, QStringLiteral("   ")); // ignored
        QCOMPARE(m->titleOf(2), QStringLiteral("Report"));
        m.reset();
        auto again = startModel(*c);
        QCOMPARE(again->count(), 3);
        QCOMPARE(again->idOf(2), first);
        QCOMPARE(again->titleOf(2), QStringLiteral("Report"));
    }

    void saveWritesTheFileAndKeepsItsForm()
    {
        auto c = startController();
        auto m = startModel(*c);
        const QString path = m_dir.filePath(QStringLiteral("q.sql"));
        const auto write = [&path](const QByteArray &bytes) {
            QFile f(path);
            return f.open(QIODevice::WriteOnly) && f.write(bytes) == bytes.size();
        };
        const auto read = [&path] {
            QFile f(path);
            return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
        };
        QVERIFY(write("\xEF\xBB\xBFSELECT 1;\r\n"));
        m->openSqlFiles(QString(), { QUrl::fromLocalFile(path) });
        QTRY_COMPARE(m->count(), 1);
        QVERIFY(!m->isModified(0));
        m->setText(0, QStringLiteral("SELECT 2;\n"));
        QVERIFY(m->isModified(0));
        QSignalSpy saved(m.get(), &EditorTabsModel::fileSaved);
        QCOMPARE(m->saveTab(0), QStringLiteral("file"));
        QTRY_COMPARE(saved.count(), 1);
        QCOMPARE(read(), QByteArray("\xEF\xBB\xBFSELECT 2;\r\n")); // BOM and CRLF kept
        QVERIFY(!m->isModified(0));

        // Someone else wrote the file: it is not overwritten without being asked for.
        QVERIFY(write("SELECT 'theirs';\n"));
        m->setText(0, QStringLiteral("SELECT 3;\n"));
        QSignalSpy conflict(m.get(), &EditorTabsModel::saveConflict);
        m->saveTab(0);
        QTRY_COMPARE(conflict.count(), 1);
        QCOMPARE(read(), QByteArray("SELECT 'theirs';\n"));
        QVERIFY(m->isModified(0));
        m->saveTab(0, true);
        QTRY_COMPARE(saved.count(), 2);
        QCOMPARE(read(), QByteArray("SELECT 3;\n"));

        // The link survives a restart.
        m->setText(0, QStringLiteral("SELECT 4;\n"));
        m.reset();
        auto again = startModel(*c);
        QVERIFY(again->isModified(0));
    }

    void aNewTabAsksForAFileOnce()
    {
        auto c = startController();
        auto m = startModel(*c);
        m->openTabWithText(QString(), QStringLiteral("SELECT 1;"));
        QVERIFY(!m->isModified(0)); // no file yet: no dot
        QCOMPARE(m->saveTab(0), QStringLiteral("needsPath"));
        const QString path = m_dir.filePath(QStringLiteral("new.sql"));
        QSignalSpy saved(m.get(), &EditorTabsModel::fileSaved);
        m->saveTabAs(0, QUrl::fromLocalFile(path));
        QTRY_COMPARE(saved.count(), 1);
        QCOMPARE(m->titleOf(0), QStringLiteral("new.sql"));
        QCOMPARE(m->saveTab(0), QStringLiteral("file"));
        QTRY_COMPARE(saved.count(), 2);
    }

    void modelContract()
    {
        auto c = startController();
        const QString conn = addConnection(*c, QStringLiteral("one"));
        QVERIFY(!conn.isEmpty());
        auto m = startModel(*c);
        QAbstractItemModelTester tester(m.get(),
                                        QAbstractItemModelTester::FailureReportingMode::Fatal);
        m->openTab(conn);
        m->openTab({});
        m->setText(1, QStringLiteral("select 1"));
        m->setConnection(1, QString());
        m->closeTab(0);
        m->openTab({});
        m->closeTab(1);
        m->closeTab(0);
        QCOMPARE(m->count(), 0);
        QCOMPARE(m->currentIndex(), -1);
    }

    void theChosenDatabaseIsStoredAndAnotherConnectionResetsIt()
    {
        auto c = startController();
        const QString one = addConnection(*c, QStringLiteral("a"));
        const QString two = addConnection(*c, QStringLiteral("b"));
        auto m = startModel(*c);
        const int row = m->openTab(one);
        m->setDatabase(row, QStringLiteral("shop"));
        QCOMPARE(m->databaseOf(row), QStringLiteral("shop"));
        QTRY_COMPARE(stored().value(row).database, QStringLiteral("shop"));
        m->setConnection(row, two);
        QCOMPARE(m->databaseOf(row), QString());
    }

    void sqlFilesOpenAsCopiesAndBadOnesAreReported()
    {
        const auto write = [&](const char *name, const QByteArray &bytes) {
            QFile f(m_dir.filePath(QString::fromLatin1(name)));
            [&] { QVERIFY(f.open(QIODevice::WriteOnly)); }();
            f.write(bytes);
            return QUrl::fromLocalFile(f.fileName());
        };
        const QUrl plain = write("report.sql", "\xEF\xBB\xBFselect 1;\r\nselect 2;\r\n");
        const QUrl wide = write("wide.sql", QByteArray("\xFF\xFEs\0;\0", 6));
        const QUrl big = write("big.sql", QByteArray(EditorTabsModel::kMaxSqlFileBytes + 1, 'x'));
        const QUrl gone = QUrl::fromLocalFile(m_dir.filePath(QStringLiteral("gone.sql")));

        auto c = startController();
        auto m = startModel(*c);
        QSignalSpy failed(m.get(), &EditorTabsModel::failed);
        m->openSqlFiles({}, { plain, wide, big, gone, plain });
        QTRY_COMPARE_WITH_TIMEOUT(m->count(), 3, kLoadMs);
        QCOMPARE(m->titleOf(0), QStringLiteral("report.sql"));
        QCOMPARE(m->textOf(0), QStringLiteral("select 1;\nselect 2;\n"));
        QCOMPARE(m->textOf(1), QStringLiteral("s;"));
        QCOMPARE(m->titleOf(2), QStringLiteral("report.sql (2)"));
        QCOMPARE(failed.size(), 2);
    }

    // A migration tab (H12 phase B): a row of the list, read-only, never stored, one per migration.
    void migrationTabsAreNotStoredAndOpenOnce()
    {
        auto c = startController();
        const QString conn = addConnection(*c, QStringLiteral("one"));
        const QString other = addConnection(*c, QStringLiteral("two"));
        QVERIFY(!conn.isEmpty() && !other.isEmpty());
        auto m = startModel(*c);
        QAbstractItemModelTester tester(m.get(),
                                        QAbstractItemModelTester::FailureReportingMode::Fatal);
        const QString name = QStringLiteral("2024_01_01_000000_create_users_table");
        QCOMPARE(m->openMigration({}, {}, name), -1);
        QCOMPARE(m->openMigration(conn, {}, {}), -1);
        QCOMPARE(m->openMigration(QUuid::createUuid().toString(QUuid::WithoutBraces), {}, name),
                 -1);

        m->openTab(conn);
        const int row = m->openMigration(conn, {}, name);
        QCOMPARE(row, 1);
        QCOMPARE(m->currentIndex(), 1);
        QVERIFY(m->isMigration(row));
        QVERIFY(!m->isData(row));
        QVERIFY(!m->isMigration(0));
        QCOMPARE(m->migrationOf(row), name);
        QCOMPARE(m->migrationOf(0), QString());
        QCOMPARE(m->titleOf(row), name);
        QCOMPARE(m->connectionIdOf(row), conn);
        QCOMPARE(m->data(m->index(row), EditorTabsModel::TabKindRole).toString(),
                 QStringLiteral("migration"));
        QVERIFY(!m->hasText(row));
        // The tab shows the name without its date; the title stays whole (the tooltip, the
        // announcements and the running check use it). A query tab shows its title as it is.
        QCOMPARE(m->data(m->index(row), EditorTabsModel::DisplayTitleRole).toString(),
                 QStringLiteral("000000_create_users_table"));
        QCOMPARE(m->titleOf(row), name);
        QCOMPARE(m->data(m->index(0), EditorTabsModel::DisplayTitleRole).toString(), m->titleOf(0));
        // Open already: shown, not duplicated; another connection's migration is another tab.
        m->setCurrentIndex(0);
        QCOMPARE(m->openMigration(conn, {}, name), row);
        QCOMPARE(m->count(), 2);
        QCOMPARE(m->currentIndex(), 1);
        QCOMPARE(m->openMigration(other, {}, name), 2);
        QCOMPARE(m->count(), 3);
        // The same migration of another database of the connection is another tab, which knows its
        // database.
        QCOMPARE(m->migrationDatabaseOf(row), QString());
        QCOMPARE(m->openMigration(conn, QStringLiteral("shop"), name), 3);
        QCOMPARE(m->migrationDatabaseOf(3), QStringLiteral("shop"));
        QCOMPARE(m->openMigration(conn, QStringLiteral("shop"), name), 3);
        QCOMPARE(m->count(), 4);
        QCOMPARE(m->migrationDatabaseOf(0), QString());
        m->closeTab(3);
        // It runs no SQL, and editing it changes nothing stored.
        QSignalSpy run(m.get(), &EditorTabsModel::runRequested);
        const QVariantMap plan = m->run(row, false, 0);
        QVERIFY(!plan.value(QStringLiteral("ok")).toBool());
        QVERIFY(!plan.value(QStringLiteral("message")).toString().isEmpty());
        QCOMPARE(run.size(), 0);
        m->flush();
        QTRY_COMPARE_WITH_TIMEOUT(stored().size(), 1, kLoadMs); // only the query tab
        m->closeTab(2);
        m->closeTab(1);
        QCOMPARE(m->count(), 1);
        m->flush();
        QCOMPARE(stored().size(), 1);
    }

    // A structure tab (H11 phase 4): a row of the list, read-only, stored as a reference, one per
    // object and connection; a data tab of the same table is another tab.
    void structureTabsAreStoredAndOpenOnce()
    {
        auto c = startController();
        const QString conn = addConnection(*c, QStringLiteral("one"));
        const QString other = addConnection(*c, QStringLiteral("two"));
        QVERIFY(!conn.isEmpty() && !other.isEmpty());
        auto m = startModel(*c);
        QAbstractItemModelTester tester(m.get(),
                                        QAbstractItemModelTester::FailureReportingMode::Fatal);
        const QStringList parts { QStringLiteral("main"), QStringLiteral("people") };
        QCOMPARE(m->openStructure({}, parts, QStringLiteral("table")), -1);
        QCOMPARE(m->openStructure(conn, {}, QStringLiteral("table")), -1);
        QCOMPARE(m->openStructure(conn, parts, QStringLiteral("column")), -1);

        m->openTab(conn);
        const int row = m->openStructure(conn, parts, QStringLiteral("table"));
        QCOMPARE(row, 1);
        QCOMPARE(m->currentIndex(), 1);
        QVERIFY(m->isStructure(row));
        QVERIFY(!m->isData(row));
        QVERIFY(!m->isMigration(row));
        QVERIFY(!m->isStructure(0));
        QCOMPARE(m->titleOf(row), QStringLiteral("people"));
        QCOMPARE(m->connectionIdOf(row), conn);
        QCOMPARE(m->data(m->index(row), EditorTabsModel::TabKindRole).toString(),
                 QStringLiteral("structure"));
        QCOMPARE(m->objectPartsOf(row), parts);
        QCOMPARE(m->objectKindOf(row), QStringLiteral("table"));
        QVERIFY(!m->hasText(row));
        // Open already: shown, not duplicated. Another kind or connection is another tab.
        m->setCurrentIndex(0);
        QCOMPARE(m->openStructure(conn, parts, QStringLiteral("table")), row);
        QCOMPARE(m->count(), 2);
        QCOMPARE(m->currentIndex(), 1);
        QCOMPARE(m->openStructure(other, parts, QStringLiteral("table")), 2);
        QCOMPARE(m->openStructure(conn, parts, QStringLiteral("view")), 3);
        QCOMPARE(m->count(), 4);
        // The data tab of the table is a different tab, found by dataRowOf.
        QCOMPARE(m->dataRowOf(conn, parts, QStringLiteral("table")), -1);
        const int data = m->openData(conn, parts, QStringLiteral("table"));
        QCOMPARE(data, 4);
        QCOMPARE(m->dataRowOf(conn, parts, QStringLiteral("table")), data);
        QCOMPARE(m->dataRowOf(other, parts, QStringLiteral("table")), -1);
        QCOMPARE(m->objectPartsOf(data), parts);
        QCOMPARE(m->data(m->index(data), EditorTabsModel::TabKindRole).toString(),
                 QStringLiteral("data"));
        // It runs no SQL.
        QSignalSpy run(m.get(), &EditorTabsModel::runRequested);
        const QVariantMap plan = m->run(row, false, 0);
        QVERIFY(!plan.value(QStringLiteral("ok")).toBool());
        QVERIFY(!plan.value(QStringLiteral("message")).toString().isEmpty());
        QCOMPARE(run.size(), 0);
        m->flush();
        // The query tab, the four structure tabs (rows 1 to 3 and the view) and the data tab.
        QTRY_COMPARE_WITH_TIMEOUT(stored().size(), 5, kLoadMs);
        while (m->count() > 1)
            m->closeTab(m->count() - 1);
        m->flush();
        QTRY_COMPARE_WITH_TIMEOUT(stored().size(), 1, kLoadMs);
    }

    // Sequences, routines and triggers (H30) have a structure tab, which keeps its kind after a
    // restart, and no data tab.
    void objectsWithOnlyADdlHaveAStructureTab()
    {
        auto c = startController();
        const QString conn = addConnection(*c, QStringLiteral("one"));
        QVERIFY(!conn.isEmpty());
        const QStringList kinds { QStringLiteral("sequence"), QStringLiteral("function"),
                                  QStringLiteral("procedure"), QStringLiteral("trigger") };
        const QStringList parts { QStringLiteral("main"), QStringLiteral("audit") };
        {
            auto m = startModel(*c);
            for (int i = 0; i < kinds.size(); ++i) {
                QCOMPARE(m->openData(conn, parts, kinds.at(i)), -1);
                // The same name with another kind is another tab.
                QCOMPARE(m->openStructure(conn, parts, kinds.at(i)), i);
                QCOMPARE(m->objectKindOf(i), kinds.at(i));
            }
            m->flush();
            QTRY_COMPARE_WITH_TIMEOUT(stored().size(), 4, kLoadMs);
        }
        auto m = startModel(*c);
        QTRY_VERIFY_WITH_TIMEOUT(m->loaded(), kLoadMs);
        QCOMPARE(m->count(), 4);
        for (int i = 0; i < kinds.size(); ++i) {
            QVERIFY(m->isStructure(i));
            QCOMPARE(m->objectKindOf(i), kinds.at(i));
            QCOMPARE(m->objectPartsOf(i), parts);
        }
    }

    // Data and structure tabs come back after a restart with the same current tab; the rows of a
    // data tab are asked for only when it is the current one.
    void objectTabsSurviveARestart()
    {
        auto c = startController();
        const QString conn = addConnection(*c, QStringLiteral("one"));
        QVERIFY(!conn.isEmpty());
        const QStringList people { QStringLiteral("main"), QStringLiteral("people") };
        const QStringList orders { QStringLiteral("main"), QStringLiteral("orders") };
        {
            auto m = startModel(*c);
            m->openTab(conn); // 0: query
            m->openStructure(conn, people, QStringLiteral("table")); // 1
            m->openData(conn, people, QStringLiteral("view")); // 2
            m->openData(conn, orders, QStringLiteral("table")); // 3: the current one
            m->openMigration(conn, {}, QStringLiteral("000000_x")); // 4: never stored
            m->setCurrentIndex(3);
            m->flush();
            QTRY_COMPARE_WITH_TIMEOUT(stored().size(), 4, kLoadMs);
        }
        QTRY_VERIFY_WITH_TIMEOUT(
            [&] {
                const auto tabs = stored();
                return tabs.size() == 4 && tabs.at(3).current;
            }(),
            kLoadMs);

        auto m = std::make_unique<EditorTabsModel>();
        QAbstractItemModelTester tester(m.get(),
                                        QAbstractItemModelTester::FailureReportingMode::Fatal);
        QSignalSpy requested(m.get(), &EditorTabsModel::dataRequested);
        m->setDatabasePath(m_db);
        m->setConnections(c.get());
        m->start();
        QTRY_VERIFY_WITH_TIMEOUT(m->loaded(), kLoadMs);
        QCOMPARE(m->count(), 4);
        QCOMPARE(m->currentIndex(), 3);
        QVERIFY(!m->isData(0) && !m->isStructure(0));
        QVERIFY(m->isStructure(1));
        QCOMPARE(m->objectPartsOf(1), people);
        QVERIFY(m->isData(2));
        QCOMPARE(m->objectKindOf(2), QStringLiteral("view"));
        QCOMPARE(m->objectKindOf(3), QStringLiteral("table"));
        QCOMPARE(m->connectionIdOf(3), conn);
        // Only the current data tab asks for its rows.
        QCOMPARE(requested.size(), 1);
        QCOMPARE(requested.at(0).at(0).toString(), m->idOf(3));
        m->setCurrentIndex(1);
        QCOMPARE(requested.size(), 1); // a structure tab reads by itself
        m->setCurrentIndex(2);
        QCOMPARE(requested.size(), 2);
        QCOMPARE(requested.at(1).at(0).toString(), m->idOf(2));
        m->setCurrentIndex(3);
        m->setCurrentIndex(2);
        QCOMPARE(requested.size(), 2); // asked once
        m->flush();
        QTRY_VERIFY_WITH_TIMEOUT(
            [&] {
                const auto tabs = stored();
                return tabs.size() == 4 && tabs.at(2).current;
            }(),
            kLoadMs);

        // Closing a restored tab forgets it.
        m->closeTab(1);
        QTRY_COMPARE_WITH_TIMEOUT(stored().size(), 3, kLoadMs);
    }

    // Mod+T: the connection of the current tree node, else that of the active tab, else none.
    void newTabConnectionRules()
    {
        auto c = startController();
        const QString a = addConnection(*c, QStringLiteral("a"));
        const QString b = addConnection(*c, QStringLiteral("b"));
        QVERIFY(!a.isEmpty() && !b.isEmpty());
        auto m = startModel(*c);

        m->openTab({}); // no tree node, no tab: no connection
        QCOMPARE(m->connectionIdOf(0), QString());
        m->openTab(a); // tree node
        QCOMPARE(m->connectionIdOf(1), a);
        m->openTab({}); // no tree node: the active tab's
        QCOMPARE(m->connectionIdOf(2), a);
        m->openTab(b); // the tree node wins over the active tab
        QCOMPARE(m->connectionIdOf(3), b);
        m->openTab(QStringLiteral("{00000000-0000-0000-0000-000000000042}")); // unknown: none
        QCOMPARE(m->connectionIdOf(4), QString());
        QCOMPARE(m->currentIndex(), 4);
        m->setCurrentIndex(0);
        m->openTab({});
        QCOMPARE(m->connectionIdOf(5), QString()); // active tab had none
    }

    void titlesAreUniqueAmongOpenTabs()
    {
        auto c = startController();
        auto m = startModel(*c);
        for (int i = 0; i < 3; ++i)
            m->openTab({});
        QCOMPARE(m->titleOf(0), QStringLiteral("Query 1"));
        QCOMPARE(m->titleOf(2), QStringLiteral("Query 3"));
        m->closeTab(1);
        m->openTab({});
        QCOMPARE(m->titleOf(2), QStringLiteral("Query 2")); // the free number is reused
        QCOMPARE(m->currentIndex(), 2);
    }

    void closingMovesTheCurrentTab()
    {
        auto c = startController();
        auto m = startModel(*c);
        for (int i = 0; i < 3; ++i)
            m->openTab({});
        m->setCurrentIndex(1);
        m->closeTab(0); // before the current one: it keeps pointing at the same tab
        QCOMPARE(m->currentIndex(), 0);
        QCOMPARE(m->titleOf(0), QStringLiteral("Query 2"));
        m->closeTab(0); // the current one: the next takes its place
        QCOMPARE(m->titleOf(m->currentIndex()), QStringLiteral("Query 3"));
        m->cycle(1);
        QCOMPARE(m->count(), 1);
        QCOMPARE(m->currentIndex(), 0);
    }

    void cycleWraps()
    {
        auto c = startController();
        auto m = startModel(*c);
        for (int i = 0; i < 3; ++i)
            m->openTab({});
        m->cycle(1);
        QCOMPARE(m->currentIndex(), 0);
        m->cycle(-1);
        QCOMPARE(m->currentIndex(), 2);
    }

    void restoresTabsTextCursorOrderAndConnection()
    {
        auto c = startController();
        const QString conn = addConnection(*c, QStringLiteral("saved"));
        {
            auto m = startModel(*c);
            m->openTab(conn);
            m->openTab({});
            m->openTab({});
            m->setText(0, QStringLiteral("select 1;\nselect 2;"));
            m->setCursor(0, 12);
            m->setText(2, QStringLiteral("third"));
            m->closeTab(1); // positions are renumbered
        }
        auto m = startModel(*c);
        QCOMPARE(m->count(), 2);
        QCOMPARE(m->currentIndex(), 1); // the tab that was active, not the first
        QCOMPARE(m->titleOf(0), QStringLiteral("Query 1"));
        QCOMPARE(m->textOf(0), QStringLiteral("select 1;\nselect 2;"));
        QCOMPARE(m->cursorOf(0), 12);
        QCOMPARE(m->connectionIdOf(0), conn);
        QCOMPARE(m->titleOf(1), QStringLiteral("Query 3"));
        QCOMPARE(m->textOf(1), QStringLiteral("third"));
        QCOMPARE(m->connectionIdOf(1), conn); // opened from the tab that had it
    }

    void saveIsDebouncedAndFlushedOnDemand()
    {
        auto c = startController();
        auto m = startModel(*c, 1000);
        m->openTab({}); // stored at once
        QTRY_COMPARE_WITH_TIMEOUT(stored().size(), 1, kLoadMs);
        m->setText(0, QStringLiteral("a"));
        m->setText(0, QStringLiteral("ab"));
        QCOMPARE(stored().value(0).text, QString()); // not yet: the debounce is running
        m->setText(0, QStringLiteral("abc"));
        QTRY_COMPARE_WITH_TIMEOUT(stored().value(0).text, QStringLiteral("abc"), kLoadMs);
        m->setSaveDelay(60000);
        m->setText(0, QStringLiteral("abcd"));
        m->flush();
        QTRY_COMPARE_WITH_TIMEOUT(stored().value(0).text, QStringLiteral("abcd"), kLoadMs);
    }

    void destroyingTheModelFlushes()
    {
        auto c = startController();
        {
            auto m = startModel(*c, 60000);
            m->openTab({});
            m->setText(0, QStringLiteral("typed just before quitting"));
            m->setCursor(0, 5);
        }
        const auto tabs = stored();
        QCOMPARE(tabs.size(), 1);
        QCOMPARE(tabs.at(0).text, QStringLiteral("typed just before quitting"));
        QCOMPARE(tabs.at(0).cursorPosition, 5);
    }

    void closingDeletesTheStoredText()
    {
        auto c = startController();
        auto m = startModel(*c);
        m->openTab({});
        m->openTab({});
        m->setText(1, QStringLiteral("secret"));
        m->flush();
        QTRY_COMPARE_WITH_TIMEOUT(stored().size(), 2, kLoadMs);
        QVERIFY(m->hasText(1));
        QVERIFY(!m->hasText(0));
        m->closeTab(1);
        QTRY_COMPARE_WITH_TIMEOUT(stored().size(), 1, kLoadMs);
        QCOMPARE(stored().value(0).title, QStringLiteral("Query 1"));
    }

    void connectionChangeIsStoredAtOnce()
    {
        auto c = startController();
        const QString conn = addConnection(*c, QStringLiteral("x"));
        auto m = startModel(*c, 60000);
        m->openTab({});
        QSignalSpy changed(m.get(), &EditorTabsModel::dataChanged);
        m->setConnection(0, conn);
        QVERIFY(!changed.isEmpty());
        QTRY_VERIFY_WITH_TIMEOUT(stored().value(0).connectionId.has_value(), kLoadMs);
        const auto storedConnection = stored().value(0).connectionId;
        QVERIFY(storedConnection.has_value());
        QCOMPARE(idOf(storedConnection.value_or(QUuid())), conn);
        QCOMPARE(m->index(0).data(EditorTabsModel::ConnectionNameRole).toString(),
                 QStringLiteral("x"));
        QCOMPARE(m->index(0).data(EditorTabsModel::ColorIndexRole).toInt(), 2);
        QCOMPARE(m->index(0).data(EditorTabsModel::DefinitionRole).toString(),
                 QStringLiteral("SQL"));
    }

    // Deleting a connection leaves its tabs without one (the store does it, the model follows).
    void deletingAConnectionDetachesItsTabs()
    {
        auto c = startController();
        const QString conn = addConnection(*c, QStringLiteral("gone"));
        auto m = startModel(*c, 60000);
        m->openTab(conn);
        m->setText(0, QStringLiteral("select 1"));
        QSignalSpy removed(c.get(), &ConnectionController::connectionRemoved);
        c->remove(conn);
        QVERIFY(removed.wait(kLoadMs));
        QCOMPARE(m->connectionIdOf(0), QString());
        m->flush(); // the pending text is saved without the dead connection id
        QTRY_VERIFY_WITH_TIMEOUT(
            stored().size() == 1 && stored().value(0).text == QLatin1String("select 1"), kLoadMs);
        QVERIFY(!stored().value(0).connectionId.has_value());
    }

    void aTabOpenedBeforeTheLoadSurvivesIt()
    {
        auto c = startController();
        {
            auto m = startModel(*c);
            m->openTab({});
            m->setText(0, QStringLiteral("old"));
        }
        auto m = std::make_unique<EditorTabsModel>();
        m->setDatabasePath(m_db);
        m->setConnections(c.get());
        m->setSaveDelay(30);
        m->openTab({}); // before start()
        m->start();
        QTRY_VERIFY_WITH_TIMEOUT(m->loaded(), kLoadMs);
        QCOMPARE(m->count(), 2);
        QCOMPARE(m->textOf(0), QStringLiteral("old"));
        QCOMPARE(m->currentIndex(), 1); // the one the user just opened stays current
        QCOMPARE(m->titleOf(1),
                 QStringLiteral("Query 1")); // (a clash with the stored one is tolerated)
    }

    // ---- statements -----------------------------------------------------------------------

private slots:
    void definitionComesFromTheDialect()
    {
        auto e = sqliteTab({});
        QCOMPARE(e.model->definitionOf(0), QStringLiteral("SQL"));
        e.model->setConnection(0, QString());
        QCOMPARE(e.model->definitionOf(0), QStringLiteral("SQL")); // no connection: the fallback
    }

    void statementUnderTheCursor()
    {
        const QString text = QStringLiteral("SELECT 1;\n"
                                            "SELECT 'a;b' -- not ; here\n"
                                            "  FROM t;\n"
                                            "/* c; */ SELECT 3");
        auto e = sqliteTab(text);
        auto &m = *e.model;
        QCOMPARE(m.statementAt(0, 0).value(QStringLiteral("count")).toInt(), 3);
        QCOMPARE(indexAt(m, 0), 0);
        QCOMPARE(indexAt(m, 5), 0);
        QCOMPARE(indexAt(m, text.indexOf(QLatin1String("1;")) + 2), 0); // right after the ';'
        QCOMPARE(indexAt(m, text.indexOf(QLatin1String("a;b")) + 1), 1); // inside a string
        QCOMPARE(indexAt(m, text.indexOf(QLatin1String("not"))), 1); // inside a comment
        QCOMPARE(indexAt(m, text.indexOf(QLatin1String("FROM"))), 1);
        QCOMPARE(indexAt(m, text.indexOf(QLatin1String("c; */"))), 2); // comment before a statement
        QCOMPARE(indexAt(m, text.size()), 2); // the very end

        const QVariantMap second = m.statementAt(0, text.indexOf(QLatin1String("FROM")));
        QCOMPARE(second.value(QStringLiteral("startLine")).toInt(), 2);
        QCOMPARE(second.value(QStringLiteral("endLine")).toInt(), 3);
        QCOMPARE(m.statementAt(0, 0).value(QStringLiteral("endLine")).toInt(), 1);
    }

    // Autocompletion reads the statement while the split is still waiting for its debounce.
    void statementNowSeesWhatWasJustTyped()
    {
        auto e = sqliteTab(QStringLiteral("SELECT 1;"));
        auto &m = *e.model;
        m.setSplitDelay(60000);
        QCOMPARE(m.statementAt(0, 0).value(QStringLiteral("count")).toInt(), 1);
        m.setText(0, QStringLiteral("SELECT 1;\nSELECT 22 FROM t"));
        QCOMPARE(m.statementAt(0, 0).value(QStringLiteral("count")).toInt(), 1); // stale
        QSignalSpy changed(&m, &EditorTabsModel::statementsChanged);
        const QVariantMap now = m.statementNow(0, 20);
        QCOMPARE(now.value(QStringLiteral("count")).toInt(), 2);
        QCOMPARE(now.value(QStringLiteral("begin")).toInt(), 10);
        QCOMPARE(changed.count(), 1);
        QCOMPARE(m.statementNow(0, 20).value(QStringLiteral("count")).toInt(), 2);
        QCOMPARE(changed.count(), 1); // not split again
    }

    void betweenStatementsTheNearestPreviousOneCounts()
    {
        auto e = sqliteTab(QStringLiteral("SELECT 1;\n\n\nSELECT 2;\n\n"));
        QCOMPARE(indexAt(*e.model, 11), 0); // blank lines after the first
        QCOMPARE(indexAt(*e.model, 22), 1); // after the last
        e.model->setText(0, QStringLiteral("\n\nSELECT 1;"));
        QCOMPARE(indexAt(*e.model, 0), 0); // before the first: the first
    }

    void emptyAndCommentOnlyTextHasNoStatement()
    {
        auto e = sqliteTab(QString());
        QCOMPARE(e.model->statementAt(0, 0).value(QStringLiteral("index")).toInt(), -1);
        QCOMPARE(e.model->statementAt(0, 0).value(QStringLiteral("count")).toInt(), 0);
        e.model->setText(0, QStringLiteral("-- nothing\n/* at all */\n"));
        QVERIFY(e.model->run(0, false, 3).value(QStringLiteral("message")).toString()
                == QLatin1String("Nothing to run."));
        QVERIFY(e.model->run(0, true, 3).value(QStringLiteral("message")).toString()
                == QLatin1String("Nothing to run."));
    }

    void noConnectionHasNoStatements()
    {
        auto c = startController();
        auto m = startModel(*c);
        m->openTab({});
        m->setText(0, QStringLiteral("select 1"));
        QSignalSpy run(m.get(), &EditorTabsModel::runRequested);
        const QVariantMap plan = m->run(0, false, 0);
        QCOMPARE(plan.value(QStringLiteral("ok")).toBool(), false);
        QCOMPARE(plan.value(QStringLiteral("message")).toString(),
                 QStringLiteral("Choose a connection first."));
        QCOMPARE(m->statementAt(0, 0).value(QStringLiteral("index")).toInt(), -1);
        QCOMPARE(run.size(), 0);
        QCOMPARE(m->run(7, false, 0).value(QStringLiteral("message")).toString(),
                 QStringLiteral("No query is open."));
    }

    void runPlansTheRangesAndAnnounces()
    {
        const QString text
            = QStringLiteral("SELECT 1;\nSELECT 2\n  FROM t;\nSELECT 3;\nSELECT 4;\nSELECT 5");
        auto e = sqliteTab(text);
        auto &m = *e.model;
        QSignalSpy run(&m, &EditorTabsModel::runRequested);

        const QVariantMap one = m.run(0, false, text.indexOf(QLatin1String("FROM")));
        QVERIFY(one.value(QStringLiteral("ok")).toBool());
        QCOMPARE(one.value(QStringLiteral("kind")).toString(), QStringLiteral("statement"));
        QCOMPARE(one.value(QStringLiteral("message")).toString(),
                 QStringLiteral("Statement 2 of 5, lines 2–3"));
        const QVariantList ranges = one.value(QStringLiteral("ranges")).toList();
        QCOMPARE(ranges.size(), 1);
        const QVariantMap r = ranges.at(0).toMap();
        QCOMPARE(text.mid(r.value(QStringLiteral("begin")).toInt(),
                          r.value(QStringLiteral("end")).toInt()
                              - r.value(QStringLiteral("begin")).toInt()),
                 QStringLiteral("SELECT 2\n  FROM t"));
        QCOMPARE(run.size(), 1);
        QCOMPARE(run.at(0).at(0).toMap().value(QStringLiteral("tabId")).toString(), m.idOf(0));

        const QVariantMap first = m.run(0, false, 0);
        QCOMPARE(first.value(QStringLiteral("message")).toString(),
                 QStringLiteral("Statement 1 of 5, line 1"));

        const QVariantMap all = m.run(0, true, 0);
        QCOMPARE(all.value(QStringLiteral("kind")).toString(), QStringLiteral("all"));
        QCOMPARE(all.value(QStringLiteral("message")).toString(), QStringLiteral("5 statements"));
        QCOMPARE(all.value(QStringLiteral("ranges")).toList().size(), 5);
        QCOMPARE(run.size(), 3);

        m.setText(0, QStringLiteral("SELECT 1"));
        QCOMPARE(m.run(0, true, 0).value(QStringLiteral("message")).toString(),
                 QStringLiteral("1 statement"));
    }

    // Mod+Shift+Enter with a selection runs only the statements it touches.
    void runAllWithASelectionRunsOnlyThat()
    {
        const QString text = QStringLiteral("SELECT 1;\nSELECT 2;\nSELECT 3;\nSELECT 4;");
        auto e = sqliteTab(text);
        auto &m = *e.model;
        const int from = text.indexOf(QLatin1String("SELECT 2")) + 3; // inside the 2nd
        const int to = text.indexOf(QLatin1String("SELECT 3")) + 3; // inside the 3rd
        const QVariantMap sel = m.runSelection(0, from, from, to);
        QVERIFY(sel.value(QStringLiteral("ok")).toBool());
        QCOMPARE(sel.value(QStringLiteral("kind")).toString(), QStringLiteral("selection"));
        QCOMPARE(sel.value(QStringLiteral("ranges")).toList().size(), 2);
        QCOMPARE(sel.value(QStringLiteral("message")).toString(),
                 QStringLiteral("2 statements in the selection"));
        // An empty selection is the old behavior: everything runs.
        QCOMPARE(m.runSelection(0, from, from, from).value(QStringLiteral("kind")).toString(),
                 QStringLiteral("all"));
        QCOMPARE(m.run(0, true, from).value(QStringLiteral("count")).toInt(), 4);
    }

    // The split follows the text a little after the last edit; a run never uses a stale one.
    void splitIsDebouncedButRunIsFresh()
    {
        auto e = sqliteTab(QStringLiteral("SELECT 1;"));
        auto &m = *e.model;
        QCOMPARE(m.statementAt(0, 0).value(QStringLiteral("count")).toInt(), 1);
        QSignalSpy changed(&m, &EditorTabsModel::statementsChanged);
        m.setText(0, QStringLiteral("SELECT 1; SELECT 2;"));
        QCOMPARE(m.statementAt(0, 0).value(QStringLiteral("count")).toInt(), 1); // last split
        QTRY_VERIFY_WITH_TIMEOUT(!changed.isEmpty(), kLoadMs);
        QCOMPARE(m.statementAt(0, 0).value(QStringLiteral("count")).toInt(), 2);
        m.setText(0, QStringLiteral("SELECT 1; SELECT 2; SELECT 3;"));
        QCOMPARE(m.run(0, true, 0).value(QStringLiteral("count")).toInt(), 3);
    }

    void unicodeTextKeepsLinesAndOffsets()
    {
        const QString text = QStringLiteral("SELECT 'é\U0001F600';\nSELECT 2");
        auto e = sqliteTab(text);
        const QVariantMap second = e.model->statementAt(0, text.size());
        QCOMPARE(second.value(QStringLiteral("startLine")).toInt(), 2);
        QCOMPARE(text.mid(second.value(QStringLiteral("begin")).toInt()),
                 QStringLiteral("SELECT 2"));
    }
};

QTEST_MAIN(TstEditorTabsModel)
#include "tst_editor_tabs_model.moc"
