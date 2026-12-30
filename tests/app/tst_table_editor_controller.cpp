#include "ui/connection_controller.h"
#include "ui/table_editor_controller.h"

#include <QAbstractItemModelTester>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QUrl>
#include <QtTest>

#include <memory>

using namespace quarry;
using namespace quarry::ui;

namespace {

constexpr int kWaitMs = 20000;

} // namespace

// NOLINTBEGIN(clang-analyzer-cplusplus.NewDelete): QPointer false positive
// The table editor (H31) over the real SQLite plugin: create, read back, alter and read back; what
// runs is what was shown; a failure changes nothing; production needs the name; the tree follows.
class TstTableEditorController : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir m_dir;
    int m_files = 0;

    // Declared in this order so the editor dies before the plugins' registry.
    struct Env
    {
        std::unique_ptr<ConnectionController> controller;
        std::unique_ptr<TableEditorController> editor = std::make_unique<TableEditorController>();
        QString connection;

        SchemaTreeModel *tree() const { return controller->tree(); }
        Session *session() const { return tree()->metadataSession(connection); }
    };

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

        ConnectionProfile p;
        p.id = QUuid::createUuid();
        p.name = QStringLiteral("Shop");
        p.providerId = QStringLiteral("sqlite");
        p.production = production;
        p.values = { { QStringLiteral("file"),
                       m_dir.filePath(QStringLiteral("data-%1.db").arg(++m_files)) } };
        e.controller->model()->store()->save(p);
        e.connection = p.id.toString(QUuid::WithoutBraces);
        [&] {
            QTRY_VERIFY_WITH_TIMEOUT(e.controller->model()->indexOf(e.connection) >= 0, kWaitMs);
            e.tree()->ensureSession(e.connection);
            QTRY_VERIFY_WITH_TIMEOUT(e.tree()->canEditTables(e.connection), kWaitMs);
            QTRY_VERIFY_WITH_TIMEOUT(folder(e, QStringLiteral("tablesFolder")).isValid(), kWaitMs);
        }();
        e.editor->setConnections(e.controller.get());
        return e;
    }

    static QStringList mainScope() { return { QStringLiteral("main") }; }

    static QModelIndex folder(const Env &e, const QString &kind)
    {
        const SchemaTreeModel *tree = e.tree();
        const QModelIndex root = tree->indexOfConnection(e.connection);
        for (int i = 0; i < tree->rowCount(root); ++i)
            if (const QModelIndex at = tree->index(i, 0, root);
                tree->data(at, SchemaTreeModel::KindRole).toString() == kind)
                return at;
        return {};
    }

    static QStringList namesUnder(const Env &e, const QString &kind)
    {
        const QModelIndex parent = folder(e, kind);
        QStringList out;
        for (int i = 0; i < e.tree()->rowCount(parent); ++i)
            out << e.tree()
                       ->data(e.tree()->index(i, 0, parent), SchemaTreeModel::NameRole)
                       .toString();
        return out;
    }

    static void open(const Env &e, const QString &table)
    {
        QVERIFY(e.editor->openFor(e.connection, mainScope(), table));
        QTRY_COMPARE_WITH_TIMEOUT(e.editor->state(), QStringLiteral("ready"), kWaitMs);
        QVERIFY(!e.editor->dirty());
    }

    static void addColumn(const Env &e, const QString &name, const QString &type)
    {
        TableDraftModel *columns = e.editor->columns();
        e.editor->addColumn();
        columns->set(columns->count() - 1, QStringLiteral("name"), name);
        columns->set(columns->count() - 1, QStringLiteral("type"), type);
    }

    static void addIndex(const Env &e, const QString &name, const QString &columns)
    {
        TableDraftModel *indexes = e.editor->indexes();
        e.editor->addIndex();
        indexes->set(indexes->count() - 1, QStringLiteral("name"), name);
        indexes->set(indexes->count() - 1, QStringLiteral("columns"), columns);
    }

    static void applyAndWait(const Env &e)
    {
        QSignalSpy applied(e.editor.get(), &TableEditorController::applied);
        QVERIFY(e.editor->apply({}));
        QTRY_COMPARE_WITH_TIMEOUT(applied.size(), 1, kWaitMs);
        QCOMPARE(e.editor->state(), QStringLiteral("idle"));
    }

    // people(id PK, "Full name" text NOT NULL) with an index.
    static void createPeople(const Env &e)
    {
        open(e, {});
        e.editor->setTableName(QStringLiteral("people"));
        addColumn(e, QStringLiteral("Full name"), QStringLiteral("text"));
        e.editor->columns()->set(1, QStringLiteral("notNull"), true);
        addIndex(e, QStringLiteral("people_name"), QStringLiteral("Full name, id"));
        QVERIFY2(e.editor->review(), qPrintable(e.editor->errorMessage()));
        applyAndWait(e);
    }

    static QString cell(const TableDraftModel *model, int row, const char *key)
    {
        return model->rows().at(row).toMap().value(QLatin1String(key)).toString();
    }

    // A column that goes must not take an index along without the preview saying so.
    static void refusesToDrop(const Env &e, int column, const QString &message)
    {
        e.editor->columns()->remove(column);
        QVERIFY(!e.editor->review());
        QCOMPARE(e.editor->errorMessage(), message);
        QVERIFY(e.editor->statements().isEmpty());
    }

private slots:
    void aUniqueColumnSaysWhyItStaysInSqlite()
    {
        const Env e = start();
        QSignalSpy done(e.session(), &Session::changesApplied);
        PlannedStatement create;
        create.statement.sql = QStringLiteral("CREATE TABLE u(id integer, code text UNIQUE)");
        create.expectOneRow = false;
        e.session()->applyChanges({ create });
        QTRY_COMPARE_WITH_TIMEOUT(done.size(), 1, kWaitMs);
        open(e, QStringLiteral("u"));
        refusesToDrop(e, 1,
                      QStringLiteral("Column “code” has a UNIQUE constraint, which this engine "
                                     "cannot remove, so the column cannot be deleted."));
    }

    void droppingAColumnNeverLosesAPostgresIndexSilently()
    {
        const QUrl url(qEnvironmentVariable("QUARRY_TEST_POSTGRES_URL"));
        if (url.host().isEmpty())
            QSKIP("QUARRY_TEST_POSTGRES_URL is not set");
        const Env e = start();
        ConnectionProfile p;
        p.id = QUuid::createUuid();
        p.name = QStringLiteral("Server");
        p.providerId = QStringLiteral("postgres");
        p.passwordMode = PasswordMode::None;
        p.values = { { QStringLiteral("host"), url.host() },
                     { QStringLiteral("port"), url.port(5432) },
                     { QStringLiteral("database"), url.path().mid(1) },
                     { QStringLiteral("user"), url.userName() } };
        e.controller->model()->store()->save(p);
        const QString id = p.id.toString(QUuid::WithoutBraces);
        QTRY_VERIFY_WITH_TIMEOUT(e.controller->model()->indexOf(id) >= 0, kWaitMs);
        // The profile saves no password; libpq takes it from the environment.
        qputenv("PGPASSWORD", url.password().toUtf8());
        e.tree()->ensureSession(id);
        QTRY_VERIFY_WITH_TIMEOUT(e.tree()->canEditTables(id), kWaitMs);

        const QString table = QStringLiteral("q83_%1").arg(QCoreApplication::applicationPid());
        Session *session = e.tree()->metadataSession(id);
        const auto run = [session](const QStringList &statements) {
            QSignalSpy done(session, &Session::changesApplied);
            std::vector<PlannedStatement> plan;
            for (const QString &sql : statements) {
                PlannedStatement planned;
                planned.statement.sql = sql;
                planned.expectOneRow = false;
                plan.push_back(std::move(planned));
            }
            session->applyChanges(std::move(plan));
            return done.wait(kWaitMs);
        };
        QVERIFY(run({ QStringLiteral("CREATE TABLE %1(id int, \"Name\" text, b int, d int, f int)")
                          .arg(table),
                      QStringLiteral("CREATE INDEX %1_a ON %1(\"Name\", id)").arg(table),
                      QStringLiteral("CREATE INDEX %1_b ON %1(b) WHERE d > 0").arg(table),
                      QStringLiteral("CREATE INDEX %1_c ON %1(b) INCLUDE (f)").arg(table) }));
        const QStringList scope { url.path().mid(1), QStringLiteral("public") };
        const struct
        {
            int column;
            const char *name;
            const char *index;
        } cases[] = { { 1, "Name", "_a" }, { 3, "d", "_b" }, { 4, "f", "_c" } };
        for (const auto &c : cases) {
            QVERIFY(e.editor->openFor(id, scope, table));
            QTRY_COMPARE_WITH_TIMEOUT(e.editor->state(), QStringLiteral("ready"), kWaitMs);
            refusesToDrop(e, c.column,
                          QStringLiteral("Column “%1” is used by the index “%2”. Remove the index "
                                         "first.")
                              .arg(QLatin1String(c.name), table + QLatin1String(c.index)));
            e.editor->close();
        }
        QVERIFY(run({ QStringLiteral("DROP TABLE %1").arg(table) }));
    }

    void createReadAlterRead()
    {
        const Env e = start();
        for (TableDraftModel *model :
             { e.editor->columns(), e.editor->indexes(), e.editor->foreignKeys() })
            new QAbstractItemModelTester(model, model);
        QTRY_VERIFY_WITH_TIMEOUT(
            [&] {
                e.tree()->fetchMore(folder(e, QStringLiteral("tablesFolder")));
                e.tree()->fetchMore(folder(e, QStringLiteral("indexesFolder")));
                return namesUnder(e, QStringLiteral("indexesFolder"))
                    == QStringList { QStringLiteral("(empty)") }
                && namesUnder(e, QStringLiteral("tablesFolder"))
                    == QStringList { QStringLiteral("(empty)") };
            }(),
            kWaitMs);

        createPeople(e);
        // The tree reads the lists that were loaded again.
        QTRY_COMPARE_WITH_TIMEOUT(namesUnder(e, QStringLiteral("tablesFolder")),
                                  QStringList { QStringLiteral("people") }, kWaitMs);
        QTRY_COMPARE_WITH_TIMEOUT(namesUnder(e, QStringLiteral("indexesFolder")),
                                  QStringList { QStringLiteral("people_name") }, kWaitMs);

        open(e, QStringLiteral("people"));
        TableDraftModel *columns = e.editor->columns();
        QCOMPARE(columns->count(), 2);
        QCOMPARE(cell(columns, 0, "primaryKey"), QStringLiteral("true"));
        QCOMPARE(cell(columns, 1, "name"), QStringLiteral("Full name"));
        QCOMPARE(cell(columns, 1, "notNull"), QStringLiteral("true"));
        QCOMPARE(cell(e.editor->indexes(), 0, "columns"), QStringLiteral("Full name, id"));
        QVERIFY2(!e.editor->review(), "nothing changed");
        QVERIFY(e.editor->statements().isEmpty());
        QVERIFY(!e.editor->errorMessage().isEmpty());

        columns->set(1, QStringLiteral("name"), QStringLiteral("name"));
        QVERIFY(e.editor->dirty());
        addColumn(e, QStringLiteral("age"), QStringLiteral("integer"));
        addIndex(e, QStringLiteral("people_age"), QStringLiteral("age"));
        e.editor->setTableName(QStringLiteral("persons"));
        QVERIFY2(e.editor->review(), qPrintable(e.editor->errorMessage()));
        QCOMPARE(
            e.editor->statements(),
            (QStringList {
                QStringLiteral("ALTER TABLE \"people\" RENAME COLUMN \"Full name\" TO \"name\""),
                QStringLiteral("ALTER TABLE \"people\" ADD COLUMN \"age\" integer"),
                QStringLiteral("CREATE INDEX \"people_age\" ON \"people\" (\"age\")"),
                QStringLiteral("ALTER TABLE \"people\" RENAME TO \"persons\"") }));
        QSignalSpy applied(e.editor.get(), &TableEditorController::applied);
        applyAndWait(e);
        QCOMPARE(applied.at(0).at(1).toStringList(),
                 (QStringList { QStringLiteral("main"), QStringLiteral("persons") }));
        QCOMPARE(applied.at(0).at(2).toStringList(),
                 (QStringList { QStringLiteral("main"), QStringLiteral("people") }));

        open(e, QStringLiteral("persons"));
        QCOMPARE(columns->count(), 3);
        QCOMPARE(cell(columns, 1, "name"), QStringLiteral("name"));
        QCOMPARE(cell(columns, 2, "name"), QStringLiteral("age"));
        QCOMPARE(e.editor->indexes()->count(), 2);

        // A column goes with its data: the review says which.
        columns->remove(2);
        QVERIFY(!e.editor->review()); // its index has to go first
        QVERIFY(e.editor->errorMessage().contains(QStringLiteral("people_age")));
        for (int i = 1; i >= 0; --i)
            if (cell(e.editor->indexes(), i, "name") == QLatin1String("people_age"))
                e.editor->indexes()->remove(i);
        QVERIFY2(e.editor->review(), qPrintable(e.editor->errorMessage()));
        QCOMPARE(e.editor->droppedColumns(), QStringList { QStringLiteral("age") });
        applyAndWait(e);
        QTRY_COMPARE_WITH_TIMEOUT(namesUnder(e, QStringLiteral("indexesFolder")),
                                  QStringList { QStringLiteral("people_name") }, kWaitMs);
    }

    void foreignKeysPointToATableOfTheScopeOrToItself()
    {
        const Env e = start();
        createPeople(e);
        open(e, {});
        QCOMPARE(e.editor->targets(), QStringList { QStringLiteral("people") });
        e.editor->setTableName(QStringLiteral("notes"));
        addColumn(e, QStringLiteral("person"), QStringLiteral("integer"));
        addColumn(e, QStringLiteral("parent"), QStringLiteral("integer"));
        TableDraftModel *keys = e.editor->foreignKeys();
        e.editor->addForeignKey();
        keys->set(0, QStringLiteral("columns"), QStringLiteral("person"));
        QVERIFY2(!e.editor->review(), "no table chosen");
        keys->set(0, QStringLiteral("target"), 1);
        e.editor->addForeignKey();
        keys->set(1, QStringLiteral("columns"), QStringLiteral("parent"));
        keys->set(1, QStringLiteral("target"), 0);
        keys->set(1, QStringLiteral("targetColumns"), QStringLiteral("id"));
        QVERIFY2(e.editor->review(), qPrintable(e.editor->errorMessage()));
        QVERIFY(e.editor->statements().at(0).contains(
            QStringLiteral("FOREIGN KEY (\"person\") REFERENCES \"people\"")));
        QVERIFY(e.editor->statements().at(0).contains(
            QStringLiteral("FOREIGN KEY (\"parent\") REFERENCES \"notes\" (\"id\")")));
        applyAndWait(e);

        open(e, QStringLiteral("notes"));
        QCOMPARE(keys->count(), 2);
        QCOMPARE(cell(keys, 0, "removable"), QStringLiteral("false")); // SQLite cannot
        QVERIFY(!e.editor->alterColumns());
        QVERIFY(!e.editor->alterConstraints());
        e.editor->columns()->remove(1);
        QVERIFY(!e.editor->review());
    }

    void theFormSaysWhatIsMissing()
    {
        const Env e = start();
        createPeople(e);
        TableDraftModel *columns = e.editor->columns();
        QStringList messages;
        const auto refused = [&] {
            const bool ok = e.editor->review();
            messages << e.editor->errorMessage();
            return !ok && !e.editor->errorMessage().isEmpty() && e.editor->statements().isEmpty();
        };
        open(e, {});
        QVERIFY(refused()); // no name
        e.editor->setTableName(QStringLiteral("t"));
        e.editor->addColumn();
        QVERIFY(refused()); // a column without a name
        columns->set(1, QStringLiteral("name"), QStringLiteral("id"));
        columns->set(1, QStringLiteral("type"), QStringLiteral("text"));
        QVERIFY(refused()); // twice the same
        columns->set(1, QStringLiteral("name"), QStringLiteral("a"));
        columns->set(1, QStringLiteral("type"), QString());
        QVERIFY(refused()); // no type
        columns->remove(1);
        addIndex(e, QStringLiteral("ix"), QStringLiteral("nope"));
        QVERIFY(refused()); // not a column
        e.editor->indexes()->remove(0);
        columns->remove(0);
        QVERIFY(refused()); // no columns

        open(e, QStringLiteral("people"));
        addColumn(e, QStringLiteral("age"), QStringLiteral("integer"));
        columns->set(2, QStringLiteral("notNull"), true);
        QVERIFY(refused()); // NOT NULL without a default, with rows there
        open(e, QStringLiteral("people"));
        e.editor->indexes()->remove(0);
        columns->remove(0);
        QVERIFY(refused()); // the key of a table that exists
        QCOMPARE(QSet<QString>(messages.begin(), messages.end()).size(), messages.size());
    }

    // The second statement fails: the first one is undone, and the form keeps what was typed.
    void aFailureChangesNothing()
    {
        const Env e = start();
        createPeople(e);
        open(e, QStringLiteral("people"));
        addColumn(e, QStringLiteral("age"), QStringLiteral("integer"));
        addIndex(e, QStringLiteral("people_name"), QStringLiteral("age")); // the name is taken
        QVERIFY2(e.editor->review(), qPrintable(e.editor->errorMessage()));
        const QStringList shown = e.editor->statements();
        QCOMPARE(shown.size(), 2);
        QSignalSpy failed(e.editor.get(), &TableEditorController::applyFailed);
        QVERIFY(e.editor->apply({}));
        QTRY_COMPARE_WITH_TIMEOUT(failed.size(), 1, kWaitMs);
        QCOMPARE(e.editor->state(), QStringLiteral("ready"));
        QVERIFY(!e.editor->errorMessage().isEmpty());
        QVERIFY(e.editor->errorHint().contains(QLatin1Char('2')));
        QCOMPARE(e.editor->statements(), shown);
        QCOMPARE(e.editor->columns()->count(), 3);
        open(e, QStringLiteral("people"));
        QCOMPARE(e.editor->columns()->count(), 2);
    }

    void productionNeedsTheName()
    {
        const Env e = start(true);
        open(e, {});
        QVERIFY(e.editor->production());
        e.editor->setTableName(QStringLiteral("t"));
        QVERIFY(e.editor->review());
        QVERIFY(!e.editor->apply({}));
        QVERIFY(!e.editor->apply(QStringLiteral("shop")));
        QCOMPARE(e.editor->state(), QStringLiteral("ready"));
        QSignalSpy applied(e.editor.get(), &TableEditorController::applied);
        QVERIFY(e.editor->apply(QStringLiteral("Shop")));
        QTRY_COMPARE_WITH_TIMEOUT(applied.size(), 1, kWaitMs);
    }

    void aClosedConnectionIsSaid()
    {
        const Env e = start();
        e.tree()->disconnectConnection(e.connection);
        QVERIFY(!e.tree()->canEditTables(e.connection));
        QVERIFY(e.editor->openFor(e.connection, mainScope(), {}));
        QCOMPARE(e.editor->state(), QStringLiteral("failed"));
        QVERIFY(!e.editor->errorMessage().isEmpty());
    }

    void theScopeOfANewTable()
    {
        const Env e = start();
        const QVariantMap scope = e.tree()->tableScopeOf(e.tree()->indexOfConnection(e.connection));
        QVERIFY(scope.value(QStringLiteral("valid")).toBool());
        QCOMPARE(scope.value(QStringLiteral("parts")).toStringList(), mainScope());
        QVERIFY(!e.tree()->tableScopeOf({}).value(QStringLiteral("valid")).toBool());
    }

    // The real TableEditorDialog.qml: the form, the review and the name in production. The keyboard
    // and accessibility pass over the whole window is in tst_table_editor.qml.
    void theDialogCreatesAndEditsATable()
    {
        // Every dialog of the app reads parent.width, which is null until the host has a window.
        QTest::failOnWarning(QRegularExpression(
            QStringLiteral("(TableEditor|StatementList)(?!.*'(width|height)' of null)")));
        const Env e = start(true);
        QQmlEngine engine;
        QQmlComponent component(&engine);
        component.setData("import QtQuick\n"
                          "Item { id: host; required property var connections\n"
                          "property alias dialog: d\n"
                          "TableEditorDialog { id: d; connections: host.connections } }",
                          QUrl::fromLocalFile(QStringLiteral(QUARRY_APP_QML_DIR "/TestHost.qml")));
        const std::unique_ptr<QObject> created(component.createWithInitialProperties(
            { { QStringLiteral("connections"),
                QVariant::fromValue<QObject *>(e.controller.get()) } }));
        auto *host = qobject_cast<QQuickItem *>(created.get());
        QVERIFY2(host != nullptr, qPrintable(component.errorString()));
        QQuickWindow window;
        window.resize(1000, 700);
        host->setParentItem(window.contentItem());
        host->setSize(QSizeF(window.size()));
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));

        auto *dialog = host->property("dialog").value<QObject *>();
        QVERIFY(dialog != nullptr);
        const auto part = [](const QObject *of, const char *name) {
            return of->property(name).value<QObject *>();
        };
        auto *editor = part(dialog, "editor");
        auto *form = part(dialog, "form");
        QVERIFY(editor != nullptr && form != nullptr);
        const auto openFor = [&](const QString &table) {
            QMetaObject::invokeMethod(dialog, "openFor", QVariant(e.connection),
                                      QVariant(mainScope()), QVariant(table));
            QTRY_VERIFY_WITH_TIMEOUT(dialog->property("opened").toBool(), kWaitMs);
            QTRY_COMPARE_WITH_TIMEOUT(editor->property("state").toString(), QStringLiteral("ready"),
                                      kWaitMs);
            QTRY_VERIFY(part(form, "nameField")->property("activeFocus").toBool());
        };

        openFor({});
        QTest::keyClick(&window, Qt::Key_T);
        QCOMPARE(editor->property("tableName").toString(), QStringLiteral("t"));
        QCOMPARE(part(form, "columnRows")->property("count").toInt(), 1);
        QMetaObject::invokeMethod(dialog, "review");
        QVERIFY(dialog->property("reviewing").toBool());
        QCOMPARE(part(dialog, "list")->property("count").toInt(), 1);
        QVERIFY(part(dialog, "list")->property("visible").toBool());
        QVERIFY(!form->property("visible").toBool());
        QVERIFY(!part(dialog, "applyButton")->property("enabled").toBool()); // production
        QVERIFY(part(dialog, "nameInput")->property("visible").toBool());
        auto *field = part(part(dialog, "nameInput"), "field");
        QVERIFY(field != nullptr);
        QMetaObject::invokeMethod(field, "forceActiveFocus");
        QTRY_VERIFY(field->property("activeFocus").toBool());
        for (const char ch : { 'S', 'h', 'o', 'p' })
            QTest::keyClick(&window, ch);
        QCOMPARE(field->property("text").toString(), QStringLiteral("Shop"));
        QTRY_VERIFY(part(dialog, "applyButton")->property("enabled").toBool());
        QMetaObject::invokeMethod(dialog, "apply");
        QTRY_VERIFY_WITH_TIMEOUT(!dialog->property("visible").toBool(), kWaitMs);

        openFor(QStringLiteral("t")); // SQLite says its limits and turns off what it cannot change
        QVERIFY(part(form, "limitsText")->property("visible").toBool());
        QQuickItem *row = nullptr;
        QMetaObject::invokeMethod(part(form, "columnRows"), "itemAt", qReturnArg(row), 0);
        QVERIFY(row != nullptr);
        QVERIFY(part(row, "firstField")->property("enabled").toBool());
        QVERIFY(!part(row, "typeField")->property("enabled").toBool());
        QTest::keyClick(&window, Qt::Key_X);
        QVERIFY(editor->property("dirty").toBool());
        QTest::keyClick(&window, Qt::Key_Escape); // asks before the form is lost
        QTRY_VERIFY(part(dialog, "discardDialog")->property("opened").toBool());
        QVERIFY(dialog->property("visible").toBool());
    }
};

// NOLINTEND(clang-analyzer-cplusplus.NewDelete)

QTEST_MAIN(TstTableEditorController)
#include "tst_table_editor_controller.moc"
