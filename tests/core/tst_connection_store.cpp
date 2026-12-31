#include <quarry/connection_store.h>

#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QtTest>

#include <sqlite3.h>

using namespace quarry;

namespace {

const QString kSecret = QStringLiteral("S3cr3t-Pa55w0rd-XYZZY");

ConnectionProfile makeProfile(const QString &name = QStringLiteral("Local"))
{
    ConnectionProfile p;
    p.name = name;
    p.providerId = QStringLiteral("postgres");
    p.values = { { QStringLiteral("host"), QStringLiteral("localhost") },
                 { QStringLiteral("port"), 5432 } };
    p.colorIndex = 3;
    p.production = true;
    p.passwordMode = PasswordMode::Saved;
    return p;
}

QByteArray readAll(const QString &path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

} // namespace

class TstConnectionStore : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase() { QStandardPaths::setTestModeEnabled(true); }
    void defaultPathEndsWithQuarryDb();
    void roundtrip();
    void recordHistoryDefaultsToTrueAndRoundtrips();
    void version2DatabaseMigratesWithRecordHistoryTrue();
    void acceptsDataFilesDefaultsToFalseAndRoundtrips();
    void createsMissingParentDirectory();
    void timestampsAreUtcAndUpdatedAtMoves();
    void validationErrors();
    void secretsAreNeverWritten();
    void touchAndRemove();
    void migrationIsIdempotentAcrossReopen();
    void futureVersionIsRefusedUntouched();
    void corruptFileFailsCleanly();
    void callsAreAsynchronous();
    void queuedWorkSurvivesDestruction();
    void version13DatabaseKeepsItsConnectionsAtTheTopLevel();
    void foldersPersistWithTheirConnectionsAndFold();
    void folderNamesAreNeitherEmptyNorRepeated();
    void removingAFolderKeepsItsConnections();
    void movingToAMissingFolderFails();
};

void TstConnectionStore::defaultPathEndsWithQuarryDb()
{
    QVERIFY(ConnectionStore::defaultDatabasePath().endsWith(QLatin1String("/quarry.db")));
}

void TstConnectionStore::roundtrip()
{
    QTemporaryDir dir;
    ConnectionStore store(dir.filePath(QStringLiteral("quarry.db")));
    QSignalSpy loaded(&store, &ConnectionStore::loaded);
    QSignalSpy saved(&store, &ConnectionStore::saved);
    QSignalSpy removed(&store, &ConnectionStore::removed);
    QSignalSpy failed(&store, &ConnectionStore::failed);

    store.load();
    QTRY_COMPARE(loaded.count(), 1);
    QVERIFY(loaded.at(0).at(0).value<QList<ConnectionProfile>>().isEmpty());

    store.save(makeProfile());
    QTRY_COMPARE(saved.count(), 1);
    const auto first = saved.at(0).at(0).value<ConnectionProfile>();
    QVERIFY(!first.id.isNull());
    QVERIFY(first.createdAt.isValid());
    QCOMPARE(first.createdAt, first.updatedAt);
    QVERIFY(!first.lastUsedAt.has_value());
    QCOMPARE(first.values.value(QStringLiteral("host")).toString(), QStringLiteral("localhost"));
    QCOMPARE(first.values.value(QStringLiteral("port")).toInt(), 5432);
    QCOMPARE(first.colorIndex, 3);
    QVERIFY(first.production);
    QCOMPARE(first.passwordMode, PasswordMode::Saved);

    auto edited = first;
    edited.name = QStringLiteral("Renamed");
    edited.production = false;
    store.save(edited);
    QTRY_COMPARE(saved.count(), 2);
    const auto second = saved.at(1).at(0).value<ConnectionProfile>();
    QCOMPARE(second.id, first.id);
    QCOMPARE(second.name, QStringLiteral("Renamed"));
    QCOMPARE(second.createdAt, first.createdAt);

    store.load();
    QTRY_COMPARE(loaded.count(), 2);
    const auto all = loaded.at(1).at(0).value<QList<ConnectionProfile>>();
    QCOMPARE(all.size(), 1);
    QCOMPARE(all.at(0).name, QStringLiteral("Renamed"));
    QVERIFY(!all.at(0).production);

    store.remove(first.id);
    QTRY_COMPARE(removed.count(), 1);
    QCOMPARE(removed.at(0).at(0).toUuid(), first.id);
    store.load();
    QTRY_COMPARE(loaded.count(), 3);
    QVERIFY(loaded.at(2).at(0).value<QList<ConnectionProfile>>().isEmpty());
    QCOMPARE(failed.count(), 0);
}

void TstConnectionStore::recordHistoryDefaultsToTrueAndRoundtrips()
{
    QTemporaryDir dir;
    ConnectionStore store(dir.filePath(QStringLiteral("quarry.db")));
    QSignalSpy loaded(&store, &ConnectionStore::loaded);
    QSignalSpy saved(&store, &ConnectionStore::saved);

    store.save(makeProfile());
    QTRY_COMPARE(saved.count(), 1);
    auto profile = saved.at(0).at(0).value<ConnectionProfile>();
    QVERIFY(profile.recordHistory);

    profile.recordHistory = false;
    store.save(profile);
    QTRY_COMPARE(saved.count(), 2);
    QVERIFY(!saved.at(1).at(0).value<ConnectionProfile>().recordHistory);

    store.load();
    QTRY_COMPARE(loaded.count(), 1);
    const auto all = loaded.at(0).at(0).value<QList<ConnectionProfile>>();
    QCOMPARE(all.size(), 1);
    QVERIFY(!all.at(0).recordHistory);
}

void TstConnectionStore::version2DatabaseMigratesWithRecordHistoryTrue()
{
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("quarry.db"));
    const QUuid id = QUuid::createUuid();
    {
        // Migrations 1 and 2 as released, written by hand.
        sqlite3 *db = nullptr;
        QCOMPARE(sqlite3_open_v2(path.toUtf8().constData(), &db,
                                 SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, nullptr),
                 SQLITE_OK);
        const QByteArray sql = "CREATE TABLE connections(id TEXT PRIMARY KEY NOT NULL,"
                               " name TEXT NOT NULL, provider_id TEXT NOT NULL,"
                               " values_json TEXT NOT NULL DEFAULT '{}',"
                               " color_index INTEGER NOT NULL DEFAULT -1,"
                               " production INTEGER NOT NULL DEFAULT 0,"
                               " password_mode INTEGER NOT NULL DEFAULT 0,"
                               " created_at TEXT NOT NULL, updated_at TEXT NOT NULL,"
                               " last_used_at TEXT);"
                               "CREATE TABLE editor_tabs(id TEXT PRIMARY KEY NOT NULL,"
                               " connection_id TEXT REFERENCES connections(id) ON DELETE SET NULL,"
                               " title TEXT NOT NULL, text TEXT NOT NULL,"
                               " cursor_position INTEGER NOT NULL, position INTEGER NOT NULL,"
                               " updated_at TEXT NOT NULL);"
                               "INSERT INTO connections(id, name, provider_id, created_at,"
                               " updated_at) VALUES('"
            + id.toString(QUuid::WithoutBraces).toUtf8()
            + "','Old','sqlite','2024-01-01T00:00:00.000Z','2024-01-01T00:00:00.000Z');"
              "PRAGMA user_version=2";
        QCOMPARE(sqlite3_exec(db, sql.constData(), nullptr, nullptr, nullptr), SQLITE_OK);
        sqlite3_close(db);
    }

    ConnectionStore store(path);
    QSignalSpy loaded(&store, &ConnectionStore::loaded);
    QSignalSpy failed(&store, &ConnectionStore::failed);
    store.load();
    QTRY_COMPARE(loaded.count(), 1);
    QCOMPARE(failed.count(), 0);
    const auto all = loaded.at(0).at(0).value<QList<ConnectionProfile>>();
    QCOMPARE(all.size(), 1);
    QCOMPARE(all.at(0).id, id);
    QVERIFY(all.at(0).recordHistory);
    QVERIFY(!all.at(0).acceptsDataFiles);
}

void TstConnectionStore::acceptsDataFilesDefaultsToFalseAndRoundtrips()
{
    QTemporaryDir dir;
    ConnectionStore store(dir.filePath(QStringLiteral("quarry.db")));
    QSignalSpy loaded(&store, &ConnectionStore::loaded);
    QSignalSpy saved(&store, &ConnectionStore::saved);

    store.save(makeProfile());
    QTRY_COMPARE(saved.count(), 1);
    auto profile = saved.at(0).at(0).value<ConnectionProfile>();
    QVERIFY(!profile.acceptsDataFiles);

    profile.acceptsDataFiles = true;
    store.save(profile);
    QTRY_COMPARE(saved.count(), 2);
    QVERIFY(saved.at(1).at(0).value<ConnectionProfile>().acceptsDataFiles);

    store.load();
    QTRY_COMPARE(loaded.count(), 1);
    const auto all = loaded.at(0).at(0).value<QList<ConnectionProfile>>();
    QCOMPARE(all.size(), 1);
    QVERIFY(all.at(0).acceptsDataFiles);
}

void TstConnectionStore::createsMissingParentDirectory()
{
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("a/b/quarry.db"));
    ConnectionStore store(path);
    QSignalSpy loaded(&store, &ConnectionStore::loaded);
    store.load();
    QTRY_COMPARE(loaded.count(), 1);
    QVERIFY(QFileInfo::exists(path));
}

void TstConnectionStore::timestampsAreUtcAndUpdatedAtMoves()
{
    QTemporaryDir dir;
    ConnectionStore store(dir.filePath(QStringLiteral("quarry.db")));
    QSignalSpy saved(&store, &ConnectionStore::saved);
    const QDateTime before = QDateTime::currentDateTimeUtc().addMSecs(-5);
    store.save(makeProfile());
    QTRY_COMPARE(saved.count(), 1);
    const auto first = saved.at(0).at(0).value<ConnectionProfile>();
    QCOMPARE(first.createdAt.timeSpec(), Qt::UTC);
    QVERIFY(first.createdAt >= before);
    QVERIFY(first.createdAt <= QDateTime::currentDateTimeUtc().addMSecs(5));

    QTest::qWait(20);
    store.save(first);
    QTRY_COMPARE(saved.count(), 2);
    const auto second = saved.at(1).at(0).value<ConnectionProfile>();
    QCOMPARE(second.createdAt, first.createdAt);
    QVERIFY(second.updatedAt > first.updatedAt);
}

void TstConnectionStore::validationErrors()
{
    QTemporaryDir dir;
    ConnectionStore store(dir.filePath(QStringLiteral("quarry.db")));
    QSignalSpy saved(&store, &ConnectionStore::saved);
    QSignalSpy failed(&store, &ConnectionStore::failed);

    store.save(makeProfile(QStringLiteral("   ")));
    QTRY_COMPARE(failed.count(), 1);
    QCOMPARE(failed.at(0).at(0).value<Error>().kind, ErrorKind::Constraint);

    auto noProvider = makeProfile();
    noProvider.providerId.clear();
    store.save(noProvider);
    QTRY_COMPARE(failed.count(), 2);
    QCOMPARE(failed.at(1).at(0).value<Error>().kind, ErrorKind::Constraint);
    QCOMPARE(saved.count(), 0);
}

void TstConnectionStore::secretsAreNeverWritten()
{
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("quarry.db"));
    const QStringList suffixes { QString(), QStringLiteral("-wal"), QStringLiteral("-shm") };
    {
        ConnectionStore store(path);
        QSignalSpy saved(&store, &ConnectionStore::saved);
        QSignalSpy loaded(&store, &ConnectionStore::loaded);

        auto p = makeProfile();
        p.values.insert(QStringLiteral("password"), kSecret);
        p.values.insert(QStringLiteral("Password"), kSecret);
        p.values.insert(QStringLiteral("sshPassphrase"), kSecret);
        store.save(p, { QStringLiteral("sshPassphrase") });
        QTRY_COMPARE(saved.count(), 1);
        const auto stored = saved.at(0).at(0).value<ConnectionProfile>();
        QVERIFY(!stored.values.contains(QStringLiteral("password")));
        QVERIFY(!stored.values.contains(QStringLiteral("Password")));
        QVERIFY(!stored.values.contains(QStringLiteral("sshPassphrase")));
        QVERIFY(stored.values.contains(QStringLiteral("host")));

        store.load();
        QTRY_COMPARE(loaded.count(), 1);
        const auto all = loaded.at(0).at(0).value<QList<ConnectionProfile>>();
        QCOMPARE(all.size(), 1);
        QVERIFY(!all.at(0).values.contains(QStringLiteral("password")));
        QVERIFY(!all.at(0).values.contains(QStringLiteral("sshPassphrase")));

        // Scan while the store is still open: this is where -wal/-shm hold the data.
        QByteArray everything;
        for (const QString &suffix : suffixes) {
            const QByteArray bytes = readAll(path + suffix);
            QVERIFY2(!bytes.contains(kSecret.toUtf8()), qPrintable(suffix));
            everything += bytes;
        }
        // Sanity check of the scan itself: stored data must be visible to it.
        QVERIFY(everything.contains("localhost"));
    }
    for (const QString &suffix : suffixes)
        QVERIFY2(!readAll(path + suffix).contains(kSecret.toUtf8()), qPrintable(suffix));
}

void TstConnectionStore::touchAndRemove()
{
    QTemporaryDir dir;
    ConnectionStore store(dir.filePath(QStringLiteral("quarry.db")));
    QSignalSpy saved(&store, &ConnectionStore::saved);
    QSignalSpy failed(&store, &ConnectionStore::failed);
    QSignalSpy removed(&store, &ConnectionStore::removed);

    store.save(makeProfile());
    QTRY_COMPARE(saved.count(), 1);
    const auto p = saved.at(0).at(0).value<ConnectionProfile>();
    store.touch(p.id);
    QTRY_COMPARE(saved.count(), 2);
    const auto touched = saved.at(1).at(0).value<ConnectionProfile>();
    QVERIFY(touched.lastUsedAt.has_value());
    QCOMPARE(touched.updatedAt, p.updatedAt);

    store.touch(QUuid::createUuid());
    QTRY_COMPARE(failed.count(), 1);
    QCOMPARE(failed.at(0).at(0).value<Error>().kind, ErrorKind::NotFound);

    store.remove(QUuid::createUuid()); // unknown id is not an error
    QTRY_COMPARE(removed.count(), 1);
}

void TstConnectionStore::migrationIsIdempotentAcrossReopen()
{
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("quarry.db"));
    QUuid id;
    for (int round = 0; round < 3; ++round) {
        ConnectionStore store(path);
        QSignalSpy loaded(&store, &ConnectionStore::loaded);
        QSignalSpy saved(&store, &ConnectionStore::saved);
        QSignalSpy failed(&store, &ConnectionStore::failed);
        if (round == 0) {
            store.save(makeProfile());
            QTRY_COMPARE(saved.count(), 1);
            id = saved.at(0).at(0).value<ConnectionProfile>().id;
        } else {
            store.load();
            QTRY_COMPARE(loaded.count(), 1);
            const auto all = loaded.at(0).at(0).value<QList<ConnectionProfile>>();
            QCOMPARE(all.size(), 1);
            QCOMPARE(all.at(0).id, id);
        }
        QCOMPARE(failed.count(), 0);
    }
    sqlite3 *db = nullptr;
    QCOMPARE(sqlite3_open_v2(path.toUtf8().constData(), &db, SQLITE_OPEN_READONLY, nullptr),
             SQLITE_OK);
    sqlite3_stmt *stmt = nullptr;
    QCOMPARE(sqlite3_prepare_v2(db, "PRAGMA user_version", -1, &stmt, nullptr), SQLITE_OK);
    QCOMPARE(sqlite3_step(stmt), SQLITE_ROW);
    QCOMPARE(sqlite3_column_int(stmt, 0), 14);
    sqlite3_finalize(stmt);
    sqlite3_close(db);
}

void TstConnectionStore::futureVersionIsRefusedUntouched()
{
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("quarry.db"));
    sqlite3 *db = nullptr;
    QCOMPARE(sqlite3_open_v2(path.toUtf8().constData(), &db,
                             SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, nullptr),
             SQLITE_OK);
    QCOMPARE(sqlite3_exec(db, "CREATE TABLE future(x); PRAGMA user_version=99", nullptr, nullptr,
                          nullptr),
             SQLITE_OK);
    sqlite3_close(db);
    const QByteArray before = readAll(path);
    QVERIFY(!before.isEmpty());

    {
        ConnectionStore store(path);
        QSignalSpy failed(&store, &ConnectionStore::failed);
        QSignalSpy saved(&store, &ConnectionStore::saved);
        store.load();
        store.save(makeProfile());
        QTRY_COMPARE(failed.count(), 2);
        const auto error = failed.at(0).at(0).value<Error>();
        QCOMPARE(error.message,
                 QStringLiteral("This database was created by a newer version of Quarry."));
        QCOMPARE(error.kind, ErrorKind::Unsupported);
        QCOMPARE(saved.count(), 0);
    }
    QCOMPARE(readAll(path), before);
}

void TstConnectionStore::corruptFileFailsCleanly()
{
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("quarry.db"));
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write(QByteArray(4096, 'x'));
    file.close();

    ConnectionStore store(path);
    QSignalSpy failed(&store, &ConnectionStore::failed);
    store.load();
    QTRY_COMPARE(failed.count(), 1);
    const auto error = failed.at(0).at(0).value<Error>();
    QVERIFY(!error.message.isEmpty());
    QVERIFY(!error.detail.isEmpty());
}

void TstConnectionStore::callsAreAsynchronous()
{
    QTemporaryDir dir;
    ConnectionStore store(dir.filePath(QStringLiteral("quarry.db")));
    QSignalSpy saved(&store, &ConnectionStore::saved);
    QSignalSpy loaded(&store, &ConnectionStore::loaded);

    // Nothing can be delivered until this thread runs its event loop.
    store.save(makeProfile());
    store.load();
    QCOMPARE(saved.count(), 0);
    QCOMPARE(loaded.count(), 0);
    QTRY_COMPARE(loaded.count(), 1);
    QCOMPARE(saved.count(), 1);
    // Operations run in call order: the load already sees the save.
    QCOMPARE(loaded.at(0).at(0).value<QList<ConnectionProfile>>().size(), 1);
}

void TstConnectionStore::queuedWorkSurvivesDestruction()
{
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("quarry.db"));
    {
        ConnectionStore store(path);
        store.save(makeProfile());
    } // destroyed right away
    ConnectionStore again(path);
    QSignalSpy loaded(&again, &ConnectionStore::loaded);
    again.load();
    QTRY_COMPARE(loaded.count(), 1);
    QCOMPARE(loaded.at(0).at(0).value<QList<ConnectionProfile>>().size(), 1);
}

void TstConnectionStore::version13DatabaseKeepsItsConnectionsAtTheTopLevel()
{
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("quarry.db"));
    ConnectionProfile before;
    {
        ConnectionStore store(path);
        QSignalSpy saved(&store, &ConnectionStore::saved);
        store.save(makeProfile());
        QTRY_COMPARE(saved.count(), 1);
        before = saved.at(0).at(0).value<ConnectionProfile>();
    }
    // Back to what version 13 left on disk.
    sqlite3 *db = nullptr;
    QCOMPARE(sqlite3_open_v2(path.toUtf8().constData(), &db, SQLITE_OPEN_READWRITE, nullptr),
             SQLITE_OK);
    QCOMPARE(sqlite3_exec(db,
                          "ALTER TABLE connections DROP COLUMN folder_id;"
                          "DROP TABLE connection_folders; PRAGMA user_version=13",
                          nullptr, nullptr, nullptr),
             SQLITE_OK);
    sqlite3_close(db);

    ConnectionStore store(path);
    QSignalSpy loaded(&store, &ConnectionStore::loaded);
    QSignalSpy failed(&store, &ConnectionStore::failed);
    store.load();
    QTRY_COMPARE(loaded.count(), 1);
    QCOMPARE(failed.count(), 0);
    const auto all = loaded.at(0).at(0).value<QList<ConnectionProfile>>();
    QCOMPARE(all.size(), 1);
    // The keychain entry is found by the id, and asked for because of the mode.
    QCOMPARE(all.at(0).id, before.id);
    QCOMPARE(all.at(0).passwordMode, PasswordMode::Saved);
    QCOMPARE(all.at(0).name, before.name);
    QCOMPARE(all.at(0).values, before.values);
    QVERIFY(all.at(0).folderId.isNull());
    QVERIFY(loaded.at(0).at(1).value<QList<ConnectionFolder>>().isEmpty());
}

void TstConnectionStore::foldersPersistWithTheirConnectionsAndFold()
{
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("quarry.db"));
    ConnectionFolder folder;
    QUuid connection;
    {
        ConnectionStore store(path);
        QSignalSpy folderSaved(&store, &ConnectionStore::folderSaved);
        QSignalSpy saved(&store, &ConnectionStore::saved);
        store.saveFolder({ {}, QStringLiteral("  Clients "), false });
        QTRY_COMPARE(folderSaved.count(), 1);
        folder = folderSaved.at(0).at(0).value<ConnectionFolder>();
        QVERIFY(!folder.id.isNull());
        QCOMPARE(folder.name, QStringLiteral("Clients"));

        store.save(makeProfile());
        QTRY_COMPARE(saved.count(), 1);
        connection = saved.at(0).at(0).value<ConnectionProfile>().id;
        store.moveToFolder(connection, folder.id);
        QTRY_COMPARE(saved.count(), 2);
        QCOMPARE(saved.at(1).at(0).value<ConnectionProfile>().folderId, folder.id);

        folder.name = QStringLiteral("Customers");
        folder.collapsed = true;
        store.saveFolder(folder);
        QTRY_COMPARE(folderSaved.count(), 2);
    }
    ConnectionStore store(path);
    QSignalSpy loaded(&store, &ConnectionStore::loaded);
    store.load();
    QTRY_COMPARE(loaded.count(), 1);
    const auto folders = loaded.at(0).at(1).value<QList<ConnectionFolder>>();
    QCOMPARE(folders.size(), 1);
    QCOMPARE(folders.at(0).id, folder.id);
    QCOMPARE(folders.at(0).name, QStringLiteral("Customers"));
    QVERIFY(folders.at(0).collapsed);
    auto profile = loaded.at(0).at(0).value<QList<ConnectionProfile>>().at(0);
    QCOMPARE(profile.folderId, folder.id);

    // The dialog saves the whole profile: that moves it too.
    QSignalSpy saved(&store, &ConnectionStore::saved);
    profile.folderId = {};
    store.save(profile);
    QTRY_COMPARE(saved.count(), 1);
    QVERIFY(saved.at(0).at(0).value<ConnectionProfile>().folderId.isNull());
}

void TstConnectionStore::folderNamesAreNeitherEmptyNorRepeated()
{
    QTemporaryDir dir;
    ConnectionStore store(dir.filePath(QStringLiteral("quarry.db")));
    QSignalSpy folderSaved(&store, &ConnectionStore::folderSaved);
    QSignalSpy folderFailed(&store, &ConnectionStore::folderFailed);

    store.saveFolder({ {}, QStringLiteral("   "), false });
    QTRY_COMPARE(folderFailed.count(), 1);
    QCOMPARE(folderFailed.at(0).at(0).value<Error>().kind, ErrorKind::Constraint);

    store.saveFolder({ {}, QStringLiteral("Año"), false });
    QTRY_COMPARE(folderSaved.count(), 1);
    store.saveFolder({ {}, QStringLiteral(" AÑO "), false });
    QTRY_COMPARE(folderFailed.count(), 2);
    QCOMPARE(folderFailed.at(1).at(0).value<Error>().kind, ErrorKind::Constraint);

    // Its own name is not a repeated one.
    auto folder = folderSaved.at(0).at(0).value<ConnectionFolder>();
    folder.name = QStringLiteral("AÑO");
    store.saveFolder(folder);
    QTRY_COMPARE(folderSaved.count(), 2);
}

void TstConnectionStore::removingAFolderKeepsItsConnections()
{
    QTemporaryDir dir;
    ConnectionStore store(dir.filePath(QStringLiteral("quarry.db")));
    QSignalSpy saved(&store, &ConnectionStore::saved);
    QSignalSpy folderSaved(&store, &ConnectionStore::folderSaved);
    QSignalSpy folderRemoved(&store, &ConnectionStore::folderRemoved);
    QSignalSpy loaded(&store, &ConnectionStore::loaded);

    const ConnectionFolder folder { QUuid::createUuid(), QStringLiteral("Clients"), false };
    store.saveFolder(folder);
    auto profile = makeProfile();
    profile.folderId = folder.id;
    store.save(profile);
    QTRY_COMPARE(saved.count(), 1);
    QCOMPARE(saved.at(0).at(0).value<ConnectionProfile>().folderId, folder.id);

    store.removeFolder(folder.id);
    QTRY_COMPARE(folderRemoved.count(), 1);
    QCOMPARE(folderRemoved.at(0).at(0).toUuid(), folder.id);
    store.load();
    QTRY_COMPARE(loaded.count(), 1);
    const auto all = loaded.at(0).at(0).value<QList<ConnectionProfile>>();
    QCOMPARE(all.size(), 1);
    QVERIFY(all.at(0).folderId.isNull());
    QCOMPARE(all.at(0).passwordMode, PasswordMode::Saved);
    QVERIFY(loaded.at(0).at(1).value<QList<ConnectionFolder>>().isEmpty());
}

void TstConnectionStore::movingToAMissingFolderFails()
{
    QTemporaryDir dir;
    ConnectionStore store(dir.filePath(QStringLiteral("quarry.db")));
    QSignalSpy saved(&store, &ConnectionStore::saved);
    QSignalSpy folderFailed(&store, &ConnectionStore::folderFailed);
    store.save(makeProfile());
    QTRY_COMPARE(saved.count(), 1);
    const QUuid id = saved.at(0).at(0).value<ConnectionProfile>().id;

    store.moveToFolder(id, QUuid::createUuid());
    QTRY_COMPARE(folderFailed.count(), 1);
    QCOMPARE(folderFailed.at(0).at(0).value<Error>().kind, ErrorKind::NotFound);
    store.moveToFolder(QUuid::createUuid(), {}); // no such connection
    QTRY_COMPARE(folderFailed.count(), 2);
    QCOMPARE(saved.count(), 1);
}

QTEST_MAIN(TstConnectionStore)
#include "tst_connection_store.moc"
