#include "ui/connection_controller.h"
#include "ui/editor_tabs_model.h"
#include "ui/er_diagram_controller.h"
#include "ui/query_controller.h"

#include <QFile>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

#include <memory>

using namespace quarry;
using namespace quarry::ui;

namespace {

constexpr int kWaitMs = 20000;

} // namespace

// The ER diagram tab (H29) over the real SQLite plugin: the tab kind in the list of tabs, what the
// controller reads (tables of the database, found inside the tree's folders, and their foreign
// keys), the text equivalents, the SVG export and the failures.
class TstErDiagramController : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir m_dir;
    int m_files = 0;

    struct Env
    {
        std::unique_ptr<ConnectionController> controller;
        std::unique_ptr<EditorTabsModel> tabs;
        std::unique_ptr<QueryController> queries;
        std::unique_ptr<ErDiagramController> diagrams;
        QString connection;
    };

    Env start()
    {
        Env e;
        e.controller = std::make_unique<ConnectionController>();
        e.controller->setDatabasePath(
            m_dir.filePath(QStringLiteral("quarry-%1.db").arg(++m_files)));
        e.controller->setProviderDirectory(QStringLiteral(QUARRY_PLUGIN_DIR));
        e.controller->loadProvidersNow();
        e.controller->start();
        [&] { QTRY_VERIFY_WITH_TIMEOUT(!e.controller->model()->loading(), kWaitMs); }();

        ConnectionProfile p;
        p.id = QUuid::createUuid();
        p.name = QStringLiteral("db");
        p.providerId = QStringLiteral("sqlite");
        p.values = { { QStringLiteral("file"),
                       m_dir.filePath(QStringLiteral("data-%1.db").arg(++m_files)) } };
        e.controller->model()->store()->save(p);
        e.connection = p.id.toString(QUuid::WithoutBraces);
        [&] {
            QTRY_VERIFY_WITH_TIMEOUT(e.controller->model()->indexOf(e.connection) >= 0, kWaitMs);
        }();

        e.tabs = std::make_unique<EditorTabsModel>();
        e.tabs->setDatabasePath(m_dir.filePath(QStringLiteral("tabs-%1.db").arg(++m_files)));
        e.tabs->setConnections(e.controller.get());
        e.tabs->setSaveDelay(60000);
        e.tabs->start();
        [&] { QTRY_VERIFY_WITH_TIMEOUT(e.tabs->loaded(), kWaitMs); }();
        e.queries = std::make_unique<QueryController>();
        e.queries->setTabs(e.tabs.get());
        e.diagrams = std::make_unique<ErDiagramController>();
        e.diagrams->setConnections(e.controller.get());
        e.diagrams->setTabs(e.tabs.get());
        return e;
    }

    static void query(Env &e, const QString &sql)
    {
        const int row = e.tabs->openTab(e.connection);
        const QString id = e.tabs->idOf(row);
        e.tabs->setText(row, sql);
        e.tabs->run(row, true, static_cast<int>(sql.size()));
        QueryState *s = e.queries->stateOf(id);
        [&] { QTRY_COMPARE_WITH_TIMEOUT(s->state(), QStringLiteral("done"), kWaitMs); }();
        e.tabs->closeTab(row);
    }

    static QString state(Env &e, const QString &id)
    {
        return e.diagrams->infoOf(id).value(QStringLiteral("state")).toString();
    }

private slots:
    void theTabIsADiagramTabAndIsShownOnce()
    {
        Env e = start();
        const int row = e.tabs->openDiagram(e.connection, { QStringLiteral("main") });
        QVERIFY(row >= 0);
        QVERIFY(e.tabs->isDiagram(row));
        QVERIFY(!e.tabs->isStructure(row));
        QVERIFY(!e.tabs->isData(row));
        const auto scope = e.tabs->diagramOf(row);
        QVERIFY(scope.has_value());
        // clang-tidy does not see that QVERIFY returns, so the access is guarded again.
        QCOMPARE(scope ? scope->parts : QStringList(), QStringList { QStringLiteral("main") });
        QCOMPARE(e.tabs->data(e.tabs->index(row), EditorTabsModel::TabKindRole).toString(),
                 QStringLiteral("diagram"));
        // Asking again shows the same tab.
        QCOMPARE(e.tabs->openDiagram(e.connection, { QStringLiteral("main") }), row);
        QCOMPARE(e.tabs->count(), 1);
        // No connection, no scope, a path too deep: nothing opens.
        QCOMPARE(e.tabs->openDiagram(QUuid::createUuid().toString(QUuid::WithoutBraces),
                                     { QStringLiteral("main") }),
                 -1);
        QCOMPARE(e.tabs->openDiagram(e.connection, {}), -1);
        QCOMPARE(
            e.tabs->openDiagram(e.connection,
                                { QStringLiteral("a"), QStringLiteral("b"), QStringLiteral("c") }),
            -1);
    }

    void readsTablesAndForeignKeysOfTheDatabase()
    {
        Env e = start();
        query(e,
              QStringLiteral("CREATE TABLE customers (id INTEGER PRIMARY KEY, name TEXT);"
                             "CREATE TABLE orders (id INTEGER PRIMARY KEY, customer_id INTEGER "
                             "REFERENCES customers(id));"
                             "CREATE TABLE items (id INTEGER PRIMARY KEY, order_id INTEGER "
                             "REFERENCES orders(id), sku TEXT);"
                             "CREATE TABLE lonely (id INTEGER);"
                             "CREATE VIEW v AS SELECT * FROM customers;"));
        const int row = e.tabs->openDiagram(e.connection, { QStringLiteral("main") });
        const QString id = e.tabs->idOf(row);
        QCOMPARE(state(e, id), QStringLiteral("idle")); // nothing is read until a tab asks

        QSignalSpy changed(e.diagrams.get(), &ErDiagramController::changed);
        e.diagrams->load(id);
        [&] { QTRY_COMPARE_WITH_TIMEOUT(state(e, id), QStringLiteral("ready"), kWaitMs); }();
        QVERIFY(changed.size() >= 2);

        const QVariantMap info = e.diagrams->infoOf(id);
        QCOMPARE(info.value("tableCount").toInt(), 4); // the view is not a table
        QCOMPARE(info.value("relationCount").toInt(), 2);
        QCOMPARE(info.value("edges").toList().size(), 2);
        QCOMPARE(info.value("scope").toString(), QStringLiteral("main"));
        QVERIFY(info.value("width").toDouble() > 0);
        QVERIFY(info.value("metrics").toMap().value("row").toDouble() > 0);

        // Alphabetical, and each table says what the canvas cannot say to a reader.
        const QVariantList tables = info.value("tables").toList();
        QCOMPARE(tables.at(0).toMap().value("name").toString(), QStringLiteral("customers"));
        QVERIFY(tables.at(0).toMap().value("text").toString().contains("referenced by orders"));
        QCOMPARE(tables.at(0).toMap().value("columns").toList().size(), 2);
        const QVariantList cols = tables.at(1).toMap().value("columns").toList(); // items
        QVERIFY(cols.at(0).toMap().value("primaryKey").toBool());
        QVERIFY(cols.at(1).toMap().value("foreignKey").toBool());
        const QVariantList rels = info.value("relations").toList();
        QStringList texts;
        for (const QVariant &r : rels)
            texts << r.toMap().value("text").toString();
        texts.sort();
        QCOMPARE(
            texts,
            (QStringList { QStringLiteral("items (order_id) references orders (id)"),
                           QStringLiteral("orders (customer_id) references customers (id)") }));

        // Cached: loading again does not read again.
        const qsizetype before = changed.size();
        e.diagrams->load(id);
        QCOMPARE(changed.size(), before);
    }

    void exportsTheSvg()
    {
        Env e = start();
        query(e,
              QStringLiteral("CREATE TABLE a (id INTEGER PRIMARY KEY);"
                             "CREATE TABLE b (id INTEGER, a_id INTEGER REFERENCES a(id));"));
        const QString id
            = e.tabs->idOf(e.tabs->openDiagram(e.connection, { QStringLiteral("main") }));
        // Not ready: nothing to write.
        QVERIFY(!e.diagrams->exportSvg(id, m_dir.filePath("x.svg")).value("started").toBool());
        e.diagrams->load(id);
        [&] { QTRY_COMPARE_WITH_TIMEOUT(state(e, id), QStringLiteral("ready"), kWaitMs); }();
        QVERIFY(e.diagrams->svgOf(id).contains("<svg"));

        QVERIFY(!e.diagrams->exportSvg(id, QString()).value("started").toBool());
        QSignalSpy exported(e.diagrams.get(), &ErDiagramController::exported);
        const QString path = m_dir.filePath("out.svg");
        QVERIFY(e.diagrams->exportSvg(id, QUrl::fromLocalFile(path).toString())
                    .value("started")
                    .toBool());
        [&] { QTRY_COMPARE_WITH_TIMEOUT(exported.size(), 1, kWaitMs); }();
        QCOMPARE(exported.at(0).at(2).toString(), QString());
        QFile f(path);
        QVERIFY(f.open(QIODevice::ReadOnly));
        QVERIFY(f.readAll().contains("<line"));
        QVERIFY(e.diagrams->defaultUrl(id, "svg").toString().endsWith("/main.svg"));
        QCOMPARE(e.diagrams->localPath(QUrl::fromLocalFile(path).toString()), path);
    }

    void exportsThePngOffTheUiThread()
    {
        Env e = start();
        const QString id
            = e.tabs->idOf(e.tabs->openDiagram(e.connection, { QStringLiteral("main") }));
        const QString path = m_dir.filePath("out.png");
        // A null image (a sheet over the texture limit) is a message, not a crash.
        const QVariantMap none = e.diagrams->exportPng(id, path, QImage());
        QVERIFY(!none.value("started").toBool());
        QVERIFY(!none.value("message").toString().isEmpty());
        QVERIFY(!e.diagrams->exportPng(id, QString(), QImage(4, 4, QImage::Format_ARGB32))
                     .value("started")
                     .toBool());
        QSignalSpy exported(e.diagrams.get(), &ErDiagramController::exported);
        QImage image(8, 6, QImage::Format_ARGB32);
        image.fill(Qt::red);
        QVERIFY(e.diagrams->exportPng(id, QUrl::fromLocalFile(path).toString(), image)
                    .value("started")
                    .toBool());
        [&] { QTRY_COMPARE_WITH_TIMEOUT(exported.size(), 1, kWaitMs); }();
        QCOMPARE(exported.at(0).at(2).toString(), QString());
        QCOMPARE(QImage(path).size(), image.size());
    }

    void readsMoreTablesThanTheLimitInFlight()
    {
        Env e = start();
        QString sql;
        for (int i = 0; i < ErDiagramController::kMaxDescribing * 3; ++i)
            sql += QStringLiteral("CREATE TABLE t%1 (id INTEGER);").arg(i);
        query(e, sql);
        const QString id
            = e.tabs->idOf(e.tabs->openDiagram(e.connection, { QStringLiteral("main") }));
        e.diagrams->load(id);
        [&] { QTRY_COMPARE_WITH_TIMEOUT(state(e, id), QStringLiteral("ready"), kWaitMs); }();
        const QVariantMap info = e.diagrams->infoOf(id);
        QCOMPARE(info.value("tableCount").toInt(), ErDiagramController::kMaxDescribing * 3);
        QVERIFY(info.value("skipped").toStringList().isEmpty());
    }

    void aTabThatIsNotADiagramFailsPlainly()
    {
        Env e = start();
        const QString id = e.tabs->idOf(e.tabs->openTab(e.connection));
        e.diagrams->load(id);
        QCOMPARE(state(e, id), QStringLiteral("failed"));
        QVERIFY(!e.diagrams->infoOf(id).value("message").toString().isEmpty());
    }

    void aMissingScopeFailsAndCanBeRetried()
    {
        Env e = start();
        const QString id
            = e.tabs->idOf(e.tabs->openDiagram(e.connection, { QStringLiteral("nope") }));
        e.diagrams->load(id);
        [&] { QTRY_VERIFY_WITH_TIMEOUT(state(e, id) != QLatin1String("loading"), kWaitMs); }();
        // The engine either refuses the unknown database or lists nothing in it; both end the read.
        QVERIFY(state(e, id) == QLatin1String("failed") || state(e, id) == QLatin1String("ready"));
        if (state(e, id) == QLatin1String("ready"))
            QCOMPARE(e.diagrams->infoOf(id).value("tableCount").toInt(), 0);
        e.diagrams->reload(id);
        [&] { QTRY_VERIFY_WITH_TIMEOUT(state(e, id) != QLatin1String("loading"), kWaitMs); }();
    }
};

QTEST_MAIN(TstErDiagramController)
#include "tst_er_diagram_controller.moc"
