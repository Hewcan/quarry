#include "ui/connection_controller.h"
#include "ui/connection_form_model.h"
#include "ui/data_import_controller.h"

#include <QAbstractItemModelTester>
#include <QFile>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

using namespace quarry;
using namespace quarry::ui;

namespace {

bool writeFile(const QString &path, const QByteArray &content)
{
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(content) == content.size();
}

// A temporary connection store with the real SQLite plugin, and a CSV file to import.
struct Fixture
{
    QTemporaryDir dir;
    ConnectionController connections;
    DataImportController importer;
    QString csv = dir.filePath(QStringLiteral("people.csv"));

    bool start()
    {
        connections.setDatabasePath(dir.filePath(QStringLiteral("quarry.db")));
        connections.setProviderDirectory(QStringLiteral(QUARRY_PLUGIN_DIR));
        connections.start();
        importer.setConnections(&connections);
        return writeFile(csv, "id,name\n1,Ann\n2,Bob\n")
            && QTest::qWaitFor([this] { return !connections.model()->loading(); }, 10000);
    }

    bool load(const QList<QUrl> &files)
    {
        QSignalSpy loaded(&importer, &DataImportController::loaded);
        importer.load(files);
        return loaded.wait(10000);
    }

    // Saves a SQLite connection the way the dialog does; returns its id.
    QString save(const QString &name, const QString &file, bool accepts, bool production)
    {
        QSignalSpy saved(&connections, &ConnectionController::connectionSaved);
        connections.prepare({});
        if (!QTest::qWaitFor([this] { return connections.form()->rowCount() > 0; }, 10000))
            return {};
        connections.form()->setValue(0, file);
        if (!connections.save({ { QStringLiteral("providerId"), QStringLiteral("sqlite") },
                                { QStringLiteral("name"), name },
                                { QStringLiteral("production"), production },
                                { QStringLiteral("acceptsDataFiles"), accepts } })
            || !saved.wait(10000))
            return {};
        return saved.at(0).at(0).toString();
    }
};

} // namespace

class TstDataImportController : public QObject
{
    Q_OBJECT

private slots:
    void inspectsFilesAndReportsTheBadOnes()
    {
        Fixture f;
        QVERIFY(f.start());
        QAbstractItemModelTester tester(f.importer.tables(),
                                        QAbstractItemModelTester::FailureReportingMode::QtTest);
        const QString empty = f.dir.filePath(QStringLiteral("empty.csv"));
        QVERIFY(writeFile(empty, {}));
        QVERIFY(f.load({ QUrl::fromLocalFile(f.csv), QUrl::fromLocalFile(empty),
                         QUrl(QStringLiteral("https://example.invalid/x.csv")) }));

        DataImportTablesModel *tables = f.importer.tables();
        QCOMPARE(tables->count(), 1);
        const QModelIndex row = tables->index(0);
        QCOMPARE(row.data(DataImportTablesModel::TableNameRole).toString(),
                 QStringLiteral("people"));
        QCOMPARE(row.data(DataImportTablesModel::ColumnsTextRole).toString(),
                 QStringLiteral("id (whole number), name (text)"));
        QCOMPARE(row.data(DataImportTablesModel::PreviewCellsRole).toStringList(),
                 QStringList({ "id", "name", "1", "Ann", "2", "Bob" }));
        QCOMPARE(f.importer.loadErrors().size(), 2);

        QVERIFY(tables->ready());
        tables->setTableName(0, QStringLiteral("  "));
        QVERIFY(!tables->ready());
        tables->setTableName(0, QStringLiteral("x"));
        tables->setIncluded(0, false);
        QVERIFY(!tables->ready());
        QVERIFY(!f.importer.importToNewDatabase(f.dir.filePath(QStringLiteral("no.db"))));
    }

    void newDatabaseBecomesAConnection()
    {
        Fixture f;
        QVERIFY(f.start());
        QVERIFY(f.load({ QUrl::fromLocalFile(f.csv) }));
        QSignalSpy done(&f.importer, &DataImportController::imported);
        QVERIFY(f.importer.importToNewDatabase(f.dir.filePath(QStringLiteral("shop.db"))));
        QVERIFY(done.wait(10000));
        QVERIFY(!f.importer.importing());

        const QVariantMap table = done.at(0).at(0).toList().at(0).toMap();
        QCOMPARE(table.value(QStringLiteral("name")).toString(), QStringLiteral("people"));
        QCOMPARE(table.value(QStringLiteral("rows")).toLongLong(), 2);
        QVERIFY(done.at(0).at(2).toBool());
        const auto found
            = f.connections.model()->profile(QUuid::fromString(done.at(0).at(1).toString()));
        QVERIFY(found.has_value());
        const auto profile = found.value_or(quarry::ConnectionProfile {});
        QCOMPARE(profile.name, QStringLiteral("shop"));
        QCOMPARE(profile.providerId, QStringLiteral("sqlite"));
        QVERIFY(profile.acceptsDataFiles);
        QCOMPARE(f.importer.destinations().size(), 1);
    }

    void anExistingFileIsNeverOverwritten()
    {
        Fixture f;
        QVERIFY(f.start());
        const QString taken = f.dir.filePath(QStringLiteral("taken.db"));
        QVERIFY(writeFile(taken, "mine"));
        QVERIFY(f.load({ QUrl::fromLocalFile(f.csv) }));
        QSignalSpy failed(&f.importer, &DataImportController::importFailed);
        QVERIFY(f.importer.importToNewDatabase(taken));
        QVERIFY(failed.wait(10000));
        QCOMPARE(f.importer.errorMessage(),
                 QStringLiteral("That file already exists. Choose another name."));
        QFile file(taken);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), QByteArray("mine"));
        QCOMPARE(f.connections.model()->count(), 0);

        QVERIFY(!f.importer.importToNewDatabase(QStringLiteral("relative.db")));
        QVERIFY(!f.importer.errorMessage().isEmpty());
    }

    void importsIntoAnAcceptingConnectionAndGuardsProduction()
    {
        Fixture f;
        QVERIFY(f.start());
        // An empty file is a valid SQLite database.
        const QString devFile = f.dir.filePath(QStringLiteral("dev.db"));
        const QString prodFile = f.dir.filePath(QStringLiteral("prod.db"));
        QVERIFY(writeFile(devFile, {}) && writeFile(prodFile, {}));
        const QString plain = f.save(QStringLiteral("Plain"), devFile, false, false);
        const QString dev = f.save(QStringLiteral("Dev"), devFile, true, false);
        const QString prod = f.save(QStringLiteral("Prod"), prodFile, true, true);
        QVERIFY(!plain.isEmpty() && !dev.isEmpty() && !prod.isEmpty());
        QCOMPARE(f.importer.destinations().size(), 2);
        QVERIFY(f.load({ QUrl::fromLocalFile(f.csv) }));

        QVERIFY(!f.importer.importToConnection(plain));
        QVERIFY(!f.importer.errorMessage().isEmpty());

        QSignalSpy done(&f.importer, &DataImportController::imported);
        QVERIFY(f.importer.importToConnection(dev));
        QVERIFY(done.wait(10000));
        QVERIFY(!done.at(0).at(2).toBool());

        QSignalSpy confirm(&f.importer, &DataImportController::productionConfirmationRequired);
        QVERIFY(!f.importer.importToConnection(prod));
        QVERIFY(!f.importer.importToConnection(prod, QStringLiteral("prod")));
        QCOMPARE(confirm.count(), 2);
        QVERIFY(!f.importer.importing());
        QCOMPARE(QFileInfo(prodFile).size(), 0);
        QVERIFY(f.importer.importToConnection(prod, QStringLiteral("Prod")));
        QVERIFY(done.wait(10000));
        QVERIFY(QFileInfo(prodFile).size() > 0);
    }
};

QTEST_GUILESS_MAIN(TstDataImportController)
#include "tst_data_import_controller.moc"
