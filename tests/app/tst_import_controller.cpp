#include "ui/connection_controller.h"
#include "ui/connection_form_model.h"
#include "ui/import_controller.h"

#include <QFile>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

using namespace quarry;
using namespace quarry::ui;

namespace {

const char *const kSources = R"({
  "connections": {
    "a": { "provider": "postgresql", "driver": "postgres-jdbc", "name": "Alpha",
           "configuration": { "host": "h", "database": "d", "handlers": { "ssh_tunnel": {
             "enabled": true, "user": "u",
             "properties": { "host": "jump", "authType": "PASSWORD" } } } } },
    "b": { "provider": "generic", "driver": "sqlite_jdbc", "name": "Beta",
           "configuration": { "database": "/x.db" } },
    "c": { "provider": "oracle", "driver": "oracle_thin", "name": "Gamma",
           "configuration": {} }
  }
})";

} // namespace

class TstImportController : public QObject
{
    Q_OBJECT

private slots:
    void listsAndSavesTheChosenOnes()
    {
        QTemporaryDir dir;
        const QString source = dir.filePath(QStringLiteral("data-sources.json"));
        {
            QFile file(source);
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write(kSources);
        }
        ConnectionController connections;
        connections.setDatabasePath(dir.filePath(QStringLiteral("quarry.db")));
        connections.setProviderDirectory(QStringLiteral(QUARRY_PLUGIN_DIR));
        connections.start();
        QTRY_VERIFY_WITH_TIMEOUT(!connections.model()->loading(), 10000);

        ImportController importer;
        importer.setConnections(&connections);
        QList<SecretKind> written;
        importer.setSecretWriter([&](QUuid id, SecretKind kind, const QString &) {
            written.append(kind);
            QMetaObject::invokeMethod(
                &importer, [&importer, id, kind] { importer.secretWritten(id, kind); },
                Qt::QueuedConnection);
        });

        QSignalSpy rows(&importer, &ImportController::rowsChanged);
        importer.load(source);
        QTRY_COMPARE_WITH_TIMEOUT(rows.count(), 1, 10000);
        QCOMPARE(importer.rows().size(), 3);
        QVERIFY(!importer.rows().at(2).toMap().value(QStringLiteral("supported")).toBool());

        QSignalSpy done(&importer, &ImportController::imported);
        importer.importRows({ 0, 1, 2 }); // the unsupported one is left out
        QTRY_COMPARE_WITH_TIMEOUT(done.count(), 1, 10000);
        QCOMPARE(done.at(0).at(0).toInt(), 2);
        QCOMPARE(done.at(0).at(1).toInt(), 0);
        QTRY_COMPARE_WITH_TIMEOUT(connections.model()->count(), 2, 10000);
        QVERIFY(written.isEmpty()); // no passwords in this file

        // Saved ones are marked on the next look.
        importer.load(source);
        QTRY_COMPARE_WITH_TIMEOUT(rows.count(), 2, 10000);
        QVERIFY(importer.rows().at(0).toMap().value(QStringLiteral("exists")).toBool());
    }
};

QTEST_GUILESS_MAIN(TstImportController)
#include "tst_import_controller.moc"
