#include "quarry/mods/mod_manifest.h"

#include <QtTest>

using namespace quarry::mods;

class TstModManifest : public QObject
{
    Q_OBJECT
private slots:
    void test_parsesAFullManifest()
    {
        const auto parsed = parseModManifest(
            R"({"id":"acme.tools","name":"Acme","version":"1.2","main":"src/main.js",
                "permissions":["schema.read","ui.command","schema.read"]})",
            QDir::tempPath());
        QVERIFY2(parsed.ok(), qPrintable(parsed.error));
        QCOMPARE(parsed.manifest.id, QStringLiteral("acme.tools"));
        QCOMPARE(parsed.manifest.mainFile, QStringLiteral("src/main.js"));
        QCOMPARE(parsed.manifest.permissions.size(), 2); // duplicates collapse
        QVERIFY(parsed.manifest.requests(ModPermission::SchemaRead));
        QVERIFY(!parsed.manifest.requests(ModPermission::ResultsRead));
    }

    void test_defaultsAndNoPermissions()
    {
        const auto parsed = parseModManifest(R"({"id":"plain"})", QDir::tempPath());
        QVERIFY(parsed.ok());
        QCOMPARE(parsed.manifest.name, QStringLiteral("plain"));
        QCOMPARE(parsed.manifest.mainFile, QStringLiteral("main.js"));
        QVERIFY(parsed.manifest.permissions.isEmpty());
    }

    void test_apiVersion()
    {
        QCOMPARE(parseModManifest(R"({"id":"a"})", QDir::tempPath()).manifest.apiVersion,
                 kModApiVersion);
        const auto current = parseModManifest(
            QStringLiteral(R"({"id":"a","apiVersion":%1})").arg(kModApiVersion).toUtf8(),
            QDir::tempPath());
        QVERIFY(current.ok());
        const auto future = parseModManifest(
            QStringLiteral(R"({"id":"a","apiVersion":%1})").arg(kModApiVersion + 1).toUtf8(),
            QDir::tempPath());
        QVERIFY(!future.ok());
        QVERIFY(future.error.contains(QString::number(kModApiVersion + 1)));
    }

    void test_rejectsBadManifests_data()
    {
        QTest::addColumn<QByteArray>("json");
        QTest::newRow("api version text") << QByteArray(R"({"id":"a","apiVersion":"1"})");
        QTest::newRow("api version huge") << QByteArray(R"({"id":"a","apiVersion":3000000000})");
        QTest::newRow("api version 1e20") << QByteArray(R"({"id":"a","apiVersion":1e20})");
        QTest::newRow("api version negative huge")
            << QByteArray(R"({"id":"a","apiVersion":-3000000000})");
        QTest::newRow("api version zero") << QByteArray(R"({"id":"a","apiVersion":0})");
        QTest::newRow("api version fraction") << QByteArray(R"({"id":"a","apiVersion":1.5})");
        QTest::newRow("api version too new") << QByteArray(R"({"id":"a","apiVersion":9999})");
        QTest::newRow("not json") << QByteArray("nope");
        QTest::newRow("not an object") << QByteArray("[]");
        QTest::newRow("no id") << QByteArray(R"({"name":"x"})");
        QTest::newRow("bad id") << QByteArray(R"({"id":"Bad Id"})");
        QTest::newRow("unknown permission")
            << QByteArray(R"({"id":"a","permissions":["disk.write"]})");
        QTest::newRow("permissions not a list")
            << QByteArray(R"({"id":"a","permissions":"ui.command"})");
        QTest::newRow("parent path") << QByteArray(R"({"id":"a","main":"../evil.js"})");
        QTest::newRow("absolute path") << QByteArray(R"({"id":"a","main":"/etc/evil.js"})");
        QTest::newRow("drive path") << QByteArray(R"({"id":"a","main":"C:/evil.js"})");
    }

    void test_rejectsBadManifests()
    {
        QFETCH(QByteArray, json);
        const auto parsed = parseModManifest(json, QDir::tempPath());
        QVERIFY(!parsed.ok());
        QVERIFY(!parsed.error.isEmpty());
    }

    void test_permissionIdsRoundTrip()
    {
        for (ModPermission permission : allModPermissions()) {
            QCOMPARE(modPermissionFromId(modPermissionId(permission)), permission);
            QVERIFY(!modPermissionDescription(permission).isEmpty());
        }
        QVERIFY(!modPermissionFromId(u"nope").has_value());
        QVERIFY(modPermissionExposesData(ModPermission::ResultsRead));
        QVERIFY(modPermissionExposesData(ModPermission::UiPanel));
        QVERIFY(!modPermissionExposesData(ModPermission::UiCommand));
    }
};

QTEST_GUILESS_MAIN(TstModManifest)
#include "tst_mod_manifest.moc"
