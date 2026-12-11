#include "quarry/mods/mod_host.h"

#include <QtTest>

using namespace quarry::mods;

namespace {

void writeMod(const QString &root, const QString &id, const QString &permissionsJson,
              const QByteArray &script)
{
    QDir().mkpath(root + QLatin1Char('/') + id);
    QFile manifest(root + QLatin1Char('/') + id + QStringLiteral("/mod.json"));
    QVERIFY(manifest.open(QIODevice::WriteOnly));
    manifest.write(QStringLiteral(R"({"id":"%1","name":"Mod %1","permissions":%2})")
                       .arg(id, permissionsJson)
                       .toUtf8());
    manifest.close();
    QFile main(root + QLatin1Char('/') + id + QStringLiteral("/main.js"));
    QVERIFY(main.open(QIODevice::WriteOnly));
    main.write(script);
}

} // namespace

class TstModHost : public QObject
{
    Q_OBJECT
private slots:
    void init()
    {
        m_dir = std::make_unique<QTemporaryDir>();
        QVERIFY(m_dir->isValid());
    }

    void test_discoverReadsManifestsWithoutRunningCode()
    {
        writeMod(m_dir->path(), "good", R"(["ui.command"])", "throw new Error('must not run');");
        QDir().mkpath(m_dir->path() + "/broken");
        QFile bad(m_dir->path() + "/broken/mod.json");
        QVERIFY(bad.open(QIODevice::WriteOnly));
        bad.write("{not json");
        bad.close();
        QDir().mkpath(m_dir->path() + "/not-a-mod");

        ModHost host;
        QCOMPARE(host.discover(m_dir->path()), 1);
        QCOMPARE(host.problems().size(), 1);
        QCOMPARE(host.state("good"), ModState::Inactive);
        QVERIFY(host.commands().isEmpty());
        const ModActivationRequest request = host.activationRequest("good");
        QCOMPARE(request.permissions, QList<ModPermission> { ModPermission::UiCommand });
    }

    void test_activationNeedsTheUsersAcceptance()
    {
        writeMod(m_dir->path(), "a", "[]", "");
        ModHost host;
        host.discover(m_dir->path());
        QVERIFY(!host.activate("a", false));
        QCOMPARE(host.state("a"), ModState::Inactive);
        QVERIFY(host.activate("a", true));
        QCOMPARE(host.state("a"), ModState::Active);
        host.deactivate("a");
        QCOMPARE(host.state("a"), ModState::Inactive);
        QVERIFY(!host.activate("missing", true));
    }

    void test_commandRunsOnlyWhenInvokedAndCanNotify()
    {
        writeMod(m_dir->path(), "cmd", R"(["ui.command","ui.notify"])",
                 "var runs = 0;"
                 "quarry.registerCommand('hello', 'Say hello', function () {"
                 "  runs++; quarry.notify('hello ' + runs); });");
        ModHost host;
        host.discover(m_dir->path());
        QSignalSpy notes(&host, &ModHost::notification);
        QVERIFY(host.activate("cmd", true));
        QCOMPARE(host.commands().size(), 1);
        QCOMPARE(host.commands().first().title, QStringLiteral("Say hello"));
        QCOMPARE(notes.count(), 0);
        QVERIFY(host.invokeCommand("cmd", "hello"));
        QVERIFY(host.invokeCommand("cmd", "hello"));
        QTRY_COMPARE(notes.count(), 2);
        QCOMPARE(notes.at(1).at(1).toString(), QStringLiteral("hello 2"));
        QVERIFY(!host.invokeCommand("cmd", "nope"));
    }

    void test_noPermissionNoData()
    {
        writeMod(m_dir->path(), "greedy", R"(["ui.command"])", "quarry.schema();");
        int calls = 0;
        ModHost host;
        host.setSchemaProvider([&calls] {
            ++calls;
            return QVariant(QStringList { "users" });
        });
        host.discover(m_dir->path());
        QSignalSpy disabled(&host, &ModHost::modDisabled);
        QVERIFY(!host.activate("greedy", true));
        QCOMPARE(host.state("greedy"), ModState::Disabled);
        QVERIFY(host.disabledReason("greedy").contains("schema.read"));
        QCOMPARE(calls, 0);
        QCOMPARE(disabled.count(), 1);
    }

    void test_schemaWithPermission()
    {
        writeMod(m_dir->path(), "s", R"(["schema.read","ui.command","ui.notify"])",
                 "quarry.registerCommand('t', 'Tables', function () {"
                 "  quarry.notify(quarry.schema().tables.join(',')); });");
        ModHost host;
        host.setSchemaProvider([] {
            return QVariant(QVariantMap { { "tables", QStringList { "users", "orders" } } });
        });
        host.discover(m_dir->path());
        QSignalSpy notes(&host, &ModHost::notification);
        QVERIFY(host.activate("s", true));
        QVERIFY(host.invokeCommand("s", "t"));
        QTRY_COMPARE(notes.count(), 1);
        QCOMPARE(notes.at(0).at(1).toString(), QStringLiteral("users,orders"));
    }

    void test_resultsOnlyWhileTheUserRunsACommand()
    {
        writeMod(m_dir->path(), "peek", R"(["results.read","ui.command"])",
                 "quarry.registerCommand('c', 'Count', function () { quarry.results(); });");
        writeMod(m_dir->path(), "early", R"(["results.read"])", "quarry.results();");
        writeMod(m_dir->path(), "blind", R"(["ui.command"])",
                 "quarry.registerCommand('c', 'Count', function () { quarry.results(); });");
        int calls = 0;
        ModHost host;
        host.setResultsProvider([&calls] {
            ++calls;
            return QVariant(QVariantList { 1, 2 });
        });
        host.discover(m_dir->path());

        QVERIFY(!host.activate("early", true)); // at load time: no human in the loop
        QCOMPARE(calls, 0);

        QVERIFY(host.activate("peek", true));
        QVERIFY(host.invokeCommand("peek", "c"));
        QCOMPARE(calls, 1);

        QVERIFY(host.activate("blind", true)); // no results.read: the command fails and disables it
        QVERIFY(!host.invokeCommand("blind", "c"));
        QCOMPARE(calls, 1);
        QCOMPARE(host.state("blind"), ModState::Disabled);
    }

    void test_proposedSqlIsOnlyASignal()
    {
        writeMod(m_dir->path(), "p", R"(["query.propose","ui.command"])",
                 "quarry.registerCommand('c', 'Propose', function () {"
                 "  quarry.propose('DELETE FROM users'); });"
                 "try { quarry.propose('SELECT 1'); } catch (e) { var refused = true; }");
        ModHost host;
        host.discover(m_dir->path());
        QSignalSpy proposed(&host, &ModHost::queryProposed);
        QVERIFY(host.activate("p", true)); // the proposal at load time was refused (caught)
        QTest::qWait(10);
        QCOMPARE(proposed.count(), 0);
        QVERIFY(host.invokeCommand("p", "c"));
        QTRY_COMPARE(proposed.count(), 1);
        QCOMPARE(proposed.at(0).at(1).toString(), QStringLiteral("DELETE FROM users"));
    }

    void test_aHungModIsDisabledAloneAndTheOthersKeepWorking()
    {
        writeMod(m_dir->path(), "hang", "[]", "while (true) {}");
        writeMod(m_dir->path(), "fine", R"(["ui.command"])",
                 "quarry.registerCommand('c', 'Fine', function () {});");
        ModHost host;
        host.setTimeLimit(std::chrono::milliseconds(200));
        host.discover(m_dir->path());
        QVERIFY(host.activate("fine", true));
        QElapsedTimer timer;
        timer.start();
        QVERIFY(!host.activate("hang", true));
        QVERIFY(timer.elapsed() < 5000);
        QCOMPARE(host.state("hang"), ModState::Disabled);
        QCOMPARE(host.state("fine"), ModState::Active);
        QVERIFY(host.invokeCommand("fine", "c"));
    }

    void test_aHangingCommandAndAThrowingCommandDisableOnlyTheirMod()
    {
        writeMod(m_dir->path(), "slow", R"(["ui.command"])",
                 "quarry.registerCommand('c', 'Slow', function () { for (;;) {} });");
        writeMod(m_dir->path(), "boom", R"(["ui.command"])",
                 "quarry.registerCommand('c', 'Boom', function () { throw new Error('bang'); });");
        writeMod(m_dir->path(), "ok", R"(["ui.command"])",
                 "quarry.registerCommand('c', 'Ok', function () {});");
        ModHost host;
        host.setTimeLimit(std::chrono::milliseconds(200));
        host.discover(m_dir->path());
        for (const char *id : { "slow", "boom", "ok" }) {
            QVERIFY(host.activate(id, true));
        }
        QCOMPARE(host.commands().size(), 3);
        QVERIFY(!host.invokeCommand("slow", "c"));
        QVERIFY(!host.invokeCommand("boom", "c"));
        QVERIFY(host.disabledReason("boom").contains("bang"));
        QCOMPARE(host.state("slow"), ModState::Disabled);
        QCOMPARE(host.state("boom"), ModState::Disabled);
        QCOMPARE(host.state("ok"), ModState::Active);
        QCOMPARE(host.commands().size(), 1);
        QVERIFY(host.invokeCommand("ok", "c"));
        // The user can try again after fixing it.
        QVERIFY(host.activate("boom", true));
    }

    void test_theModSeesOnlyTheFrozenApi()
    {
        writeMod(
            m_dir->path(), "probe", R"(["ui.notify"])",
            "quarry.notify(Object.keys(quarry).sort().join(','));"
            "quarry.notify(String(typeof quarry.deleteLater) + typeof require + typeof process);"
            "try { quarry.extra = 1; } catch (e) {} quarry.notify(String(quarry.extra));");
        ModHost host;
        host.discover(m_dir->path());
        QSignalSpy notes(&host, &ModHost::notification);
        QVERIFY2(host.activate("probe", true), qPrintable(host.lastError()));
        QTRY_COMPARE(notes.count(), 3);
        QCOMPARE(notes.at(0).at(1).toString(),
                 QStringLiteral("notify,propose,registerCommand,results,schema"));
        QCOMPARE(notes.at(1).at(1).toString(), QStringLiteral("undefinedundefinedundefined"));
        QCOMPARE(notes.at(2).at(1).toString(), QStringLiteral("undefined"));
    }

    void test_idleHostHasNoTimersOrThreads()
    {
        writeMod(m_dir->path(), "idle", R"(["ui.command"])",
                 "quarry.registerCommand('c', 'C', function () {});");
        ModHost host;
        host.discover(m_dir->path());
        QVERIFY(host.activate("idle", true));
        QVERIFY(host.findChildren<QTimer *>().isEmpty());
        QVERIFY(host.findChildren<QThread *>().isEmpty());
        // The watchdog thread of the call is gone; the process has no extra Qt threads.
        QVERIFY(host.invokeCommand("idle", "c"));
        QVERIFY(host.findChildren<QThread *>().isEmpty());
    }

private:
    std::unique_ptr<QTemporaryDir> m_dir;
};

QTEST_GUILESS_MAIN(TstModHost)
#include "tst_mod_host.moc"
