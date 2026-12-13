#include "quarry/mods/mod_host.h"

#include <QQmlComponent>
#include <QQmlEngine>
#include <QtTest>

#include <filesystem>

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
                 QStringLiteral("apiVersion,copyText,log,notify,propose,registerCommand,"
                                "registerContextAction,registerPanel,registerShortcut,"
                                "registerTheme,results,schema"));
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

    void test_incompatibleApiVersionIsRejectedWithAClearMessage()
    {
        QDir().mkpath(m_dir->path() + "/future");
        QFile manifest(m_dir->path() + "/future/mod.json");
        QVERIFY(manifest.open(QIODevice::WriteOnly));
        manifest.write(R"({"id":"future","apiVersion":99})");
        manifest.close();
        ModHost host;
        QCOMPARE(host.discover(m_dir->path()), 0);
        QCOMPARE(host.problems().size(), 1);
        QVERIFY(host.problems().first().contains("API version 99"));
        QVERIFY(host.problems().first().contains(QString::number(kModApiVersion)));
        QVERIFY(!host.activate("future", true));
    }

    void test_modReadsTheApiVersion()
    {
        writeMod(m_dir->path(), "v", R"(["ui.notify"])",
                 "quarry.notify(String(quarry.apiVersion));");
        ModHost host;
        host.discover(m_dir->path());
        QSignalSpy notes(&host, &ModHost::notification);
        QVERIFY(host.activate("v", true));
        QTRY_COMPARE(notes.count(), 1);
        QCOMPARE(notes.at(0).at(1).toString(), QString::number(kModApiVersion));
    }

    void test_panelsLoadOnDemandAndStayInsideTheModFolder()
    {
        writeMod(m_dir->path(), "p", R"(["ui.panel"])",
                 "quarry.registerPanel('main', 'Notes', 'ui/Notes.qml');"
                 "quarry.registerPanel('gone', 'Gone', 'missing.qml');");
        QDir().mkpath(m_dir->path() + "/p/ui");
        QFile qml(m_dir->path() + "/p/ui/Notes.qml");
        QVERIFY(qml.open(QIODevice::WriteOnly));
        qml.write("import QtQuick\nItem {}\n");
        qml.close();
        ModHost host;
        host.discover(m_dir->path());
        QVERIFY(host.panels().isEmpty());
        QVERIFY(host.panelSource("p", "main").isEmpty()); // not active: nothing is read
        QSignalSpy changed(&host, &ModHost::extensionsChanged);
        QVERIFY2(host.activate("p", true), qPrintable(host.lastError()));
        QTRY_VERIFY(changed.count() >= 1);
        QCOMPARE(host.panels().size(), 2);
        QCOMPARE(host.panels().first().title, QStringLiteral("Notes"));
        const QUrl source = host.panelSource("p", "main");
        QVERIFY(source.isLocalFile());
        QVERIFY(source.path().endsWith("/p/ui/Notes.qml"));
        QVERIFY(host.panelSource("p", "gone").isEmpty()); // file missing
        QVERIFY(host.panelSource("p", "nope").isEmpty());
        host.deactivate("p");
        QVERIFY(host.panels().isEmpty());
    }

    void test_panelPathsOutsideTheFolderAreRefused()
    {
        writeMod(m_dir->path(), "esc", R"(["ui.panel"])",
                 "var bad = ['../x.qml', '/abs/x.qml', 'C:/x.qml', 'x.js'];"
                 "var n = 0; bad.forEach(function (p) {"
                 " try { quarry.registerPanel('p' + n++, 'T', p); } catch (e) {} });");
        ModHost host;
        host.discover(m_dir->path());
        QVERIFY2(host.activate("esc", true), qPrintable(host.lastError()));
        QVERIFY(host.panels().isEmpty());
    }

    void test_extensionPointsNeedTheirPermission()
    {
        writeMod(m_dir->path(), "none", "[]", "quarry.registerPanel('p', 'P', 'p.qml');");
        ModHost host;
        host.discover(m_dir->path());
        QVERIFY(!host.activate("none", true));
        QVERIFY(host.disabledReason("none").contains("ui.panel"));
    }

    void test_contextActionsThemesAndShortcuts()
    {
        writeMod(
            m_dir->path(), "ext",
            R"(["ui.menu","ui.theme","ui.shortcut","ui.command","ui.notify"])",
            "quarry.registerCommand('hello', 'Hello', function () { quarry.notify('cmd'); });"
            "quarry.registerShortcut('hello', 'Mod+Shift+H');"
            "quarry.registerContextAction('copy', 'Copy name', 'schema',"
            " function () { quarry.notify('action'); });"
            "quarry.registerContextAction('other', 'Other', 'editor', function () {});"
            "quarry.registerTheme('dusk', 'Dusk', { background: '#101820', text: '#f0f0f0' });");
        ModHost host;
        host.discover(m_dir->path());
        QSignalSpy notes(&host, &ModHost::notification);
        QVERIFY2(host.activate("ext", true), qPrintable(host.lastError()));

        QCOMPARE(host.contextActions().size(), 2);
        QCOMPARE(host.contextActions("schema").size(), 1);
        QCOMPARE(host.contextActions("schema").first().title, QStringLiteral("Copy name"));
        QVERIFY(host.invokeContextAction("ext", "copy"));
        QTRY_COMPARE(notes.count(), 1);
        QCOMPARE(notes.at(0).at(1).toString(), QStringLiteral("action"));
        QVERIFY(!host.invokeContextAction("ext", "nope"));

        QCOMPARE(host.themes().size(), 1);
        QCOMPARE(host.themes().first().tokens.value("background").toString(),
                 QStringLiteral("#101820"));

        QCOMPARE(host.shortcuts().size(), 1);
        QCOMPARE(host.shortcuts().first().commandId, QStringLiteral("hello"));
        QCOMPARE(host.shortcuts().first().sequence, QStringLiteral("Mod+Shift+H"));
    }

    void test_invalidThemesShortcutsAndTargetsAreRefused()
    {
        writeMod(m_dir->path(), "bad", R"(["ui.menu","ui.theme","ui.shortcut","ui.command"])",
                 "quarry.registerCommand('c', 'C', function () {});"
                 "function t(f) { try { f(); } catch (e) {} }"
                 "t(function () { quarry.registerTheme('a', 'A', { background: 'red' }); });"
                 "t(function () { quarry.registerTheme('b', 'B', {}); });"
                 "t(function () { quarry.registerShortcut('c', 'K'); });" // plain letter
                 "t(function () { quarry.registerShortcut('c', 'Mod+Nope'); });"
                 "t(function () { quarry.registerShortcut('ghost', 'Mod+K'); });" // no such command
                 "t(function () { quarry.registerContextAction('x', 'X', 'desktop', function () "
                 "{}); });");
        ModHost host;
        host.discover(m_dir->path());
        QVERIFY2(host.activate("bad", true), qPrintable(host.lastError()));
        QVERIFY(host.themes().isEmpty());
        QVERIFY(host.shortcuts().isEmpty());
        QVERIFY(host.contextActions().isEmpty());
    }

    void test_panelQmlLoadsOnDemandFromTheReturnedUrl()
    {
        writeMod(m_dir->path(), "q", R"(["ui.panel"])",
                 "quarry.registerPanel('main', 'Q', 'Panel.qml');");
        const QString qmlPath = m_dir->path() + "/q/Panel.qml";
        QFile qml(qmlPath);
        QVERIFY(qml.open(QIODevice::WriteOnly));
        qml.write("import QtQml\nQtObject { property string hello: \"hi\" }\n");
        qml.close();
        ModHost host;
        host.discover(m_dir->path());
        QVERIFY(host.activate("q", true));
        QQmlEngine engine;
        QQmlComponent component(&engine, host.panelSource("q", "main"));
        QVERIFY2(component.status() == QQmlComponent::Ready, qPrintable(component.errorString()));
        std::unique_ptr<QObject> object(component.create());
        QVERIFY(object);
        QCOMPARE(object->property("hello").toString(), QStringLiteral("hi"));
    }

    void test_panelSymlinkLeavingTheFolderIsRefused()
    {
        writeMod(m_dir->path(), "link", R"(["ui.panel"])",
                 "quarry.registerPanel('main', 'L', 'Evil.qml');");
        QTemporaryDir outside;
        QVERIFY(outside.isValid());
        QFile target(outside.path() + "/Secret.qml");
        QVERIFY(target.open(QIODevice::WriteOnly));
        target.write("import QtQml\nQtObject {}\n");
        target.close();
        std::error_code error;
        std::filesystem::create_symlink(target.fileName().toStdString(),
                                        (m_dir->path() + "/link/Evil.qml").toStdString(), error);
        if (error) {
            QSKIP("Symbolic links are not available here");
        }
        ModHost host;
        host.discover(m_dir->path());
        QVERIFY(host.activate("link", true));
        QVERIFY(host.panelSource("link", "main").isEmpty());
    }

    void test_deniedWithoutPermission_data()
    {
        QTest::addColumn<QString>("call");
        QTest::addColumn<QString>("permission");
        QTest::newRow("menu") << "quarry.registerContextAction('a', 'A', 'schema', function () {});"
                              << "ui.menu";
        QTest::newRow("theme") << "quarry.registerTheme('t', 'T', { background: '#000000' });"
                               << "ui.theme";
        QTest::newRow("shortcut") << "quarry.registerShortcut('c', 'Mod+K');" << "ui.shortcut";
    }

    void test_deniedWithoutPermission()
    {
        QFETCH(QString, call);
        QFETCH(QString, permission);
        // ui.command is granted so that the shortcut fails for the missing permission only.
        writeMod(m_dir->path(), "deny", R"(["ui.command"])",
                 ("quarry.registerCommand('c', 'C', function () {});" + call).toUtf8());
        ModHost host;
        host.discover(m_dir->path());
        QVERIFY(!host.activate("deny", true));
        QVERIFY(host.disabledReason("deny").contains(permission));
    }

    void test_sameIdReplacesAndEachKindIsLimited()
    {
        writeMod(m_dir->path(), "many", R"(["ui.panel"])",
                 "quarry.registerPanel('a', 'First', 'a.qml');"
                 "quarry.registerPanel('a', 'Second', 'a.qml');"
                 "var failed = 0;"
                 "for (var i = 0; i < 100; ++i) {"
                 " try { quarry.registerPanel('p' + i, 'T', 'p.qml'); } catch (e) { ++failed; } }");
        ModHost host;
        host.discover(m_dir->path());
        QVERIFY2(host.activate("many", true), qPrintable(host.lastError()));
        QCOMPARE(host.panels().size(), 64);
        QCOMPARE(host.panels().first().title, QStringLiteral("Second"));
    }

    void test_aFailingActionDisablesOnlyItsMod()
    {
        writeMod(m_dir->path(), "boom", R"(["ui.menu"])",
                 "quarry.registerContextAction('x', 'X', 'editor', function () { throw new "
                 "Error('boom'); });");
        writeMod(m_dir->path(), "slow", R"(["ui.menu"])",
                 "quarry.registerContextAction('x', 'X', 'editor', function () { for (;;) {} });");
        writeMod(m_dir->path(), "fine", R"(["ui.menu"])",
                 "quarry.registerContextAction('x', 'X', 'editor', function () {});");
        ModHost host;
        host.setTimeLimit(std::chrono::milliseconds(150));
        host.discover(m_dir->path());
        QVERIFY(host.activate("boom", true));
        QVERIFY(host.activate("slow", true));
        QVERIFY(host.activate("fine", true));
        QVERIFY(!host.invokeContextAction("boom", "x"));
        QVERIFY(!host.invokeContextAction("slow", "x"));
        QCOMPARE(host.state("boom"), ModState::Disabled);
        QCOMPARE(host.state("slow"), ModState::Disabled);
        QVERIFY(host.invokeContextAction("fine", "x"));
        QCOMPARE(host.contextActions().size(), 1); // disabled mods contribute nothing
    }

    void test_resultsAndProposeWorkInsideAContextAction()
    {
        writeMod(m_dir->path(), "ctx", R"(["ui.menu","results.read","query.propose"])",
                 "var seen = null;"
                 "quarry.registerContextAction('go', 'Go', 'results', function () {"
                 " seen = quarry.results(); quarry.propose('select 1'); });"
                 "try { quarry.results(); } catch (e) { quarry.registerContextAction("
                 "'late', 'Late', 'results', function () {}); }");
        ModHost host;
        host.setResultsProvider([] { return QVariant(QVariantList { 1, 2 }); });
        host.discover(m_dir->path());
        QSignalSpy proposed(&host, &ModHost::queryProposed);
        QVERIFY2(host.activate("ctx", true), qPrintable(host.lastError()));
        // During activation results() throws, so the fallback action was registered.
        QCOMPARE(host.contextActions("results").size(), 2);
        QVERIFY(host.invokeContextAction("ctx", "go"));
        QTRY_COMPARE(proposed.count(), 1);
        QCOMPARE(proposed.at(0).at(1).toString(), QStringLiteral("select 1"));
    }

    void test_shortcutSequences_data()
    {
        QTest::addColumn<QString>("sequence");
        QTest::addColumn<bool>("accepted");
        QTest::newRow("F1 alone") << "F1" << true;
        QTest::newRow("F12 alone") << "F12" << true;
        QTest::newRow("F13") << "F13" << false;
        QTest::newRow("Shift+K") << "Shift+K" << false;
        QTest::newRow("Shift+F5") << "Shift+F5" << true;
        QTest::newRow("Alt+K") << "Alt+K" << true;
        QTest::newRow("Mod+Shift+Alt+K") << "Mod+Shift+Alt+K" << true;
        QTest::newRow("Mod+Mod+K") << "Mod+Mod+K" << false;
        QTest::newRow("Shift+Shift+F1") << "Shift+Shift+F1" << false;
        QTest::newRow("lowercase") << "Mod+k" << false;
        QTest::newRow("empty") << "" << false;
    }

    void test_shortcutSequences()
    {
        QFETCH(QString, sequence);
        QFETCH(bool, accepted);
        writeMod(m_dir->path(), "sc", R"(["ui.command","ui.shortcut"])",
                 ("quarry.registerCommand('c', 'C', function () {});"
                  "try { quarry.registerShortcut('c', '"
                  + sequence + "'); } catch (e) {}")
                     .toUtf8());
        ModHost host;
        host.discover(m_dir->path());
        QVERIFY(host.activate("sc", true));
        QCOMPARE(host.shortcuts().size(), accepted ? 1 : 0);
    }

    void test_logAndConsoleNeedNoPermission()
    {
        writeMod(m_dir->path(), "chatty", "[]",
                 "quarry.log('warn', 'careful');"
                 "console.log('a', 1, { b: 2 }); console.error(new Error('bad'));"
                 "quarry.log('nonsense', 'x'); quarry.log('ERROR', 'y');");
        ModHost host;
        host.discover(m_dir->path());
        QSignalSpy logged(&host, &ModHost::logged);
        QVERIFY2(host.activate("chatty", true), qPrintable(host.lastError()));
        const QList<ModLogEntry> lines = host.logs("chatty");
        QCOMPARE(lines.size(), 5);
        QCOMPARE(lines.at(0).level, ModLogLevel::Warn);
        QCOMPARE(lines.at(0).text, QStringLiteral("careful"));
        QCOMPARE(lines.at(1).level, ModLogLevel::Info);
        QCOMPARE(lines.at(1).text, QStringLiteral("a 1 {\"b\":2}"));
        QCOMPARE(lines.at(2).level, ModLogLevel::Error);
        QCOMPARE(lines.at(2).text, QStringLiteral("Error: bad"));
        QCOMPARE(lines.at(3).level, ModLogLevel::Info); // unknown level
        QCOMPARE(lines.at(4).level, ModLogLevel::Error); // levels are case-insensitive
        QVERIFY(lines.at(0).timestampMs > 0);
        QTRY_COMPARE(logged.count(), 5);
    }

    void test_logLinesAreCappedInSizeAndCount()
    {
        writeMod(m_dir->path(), "flood", "[]",
                 "quarry.log('info', 'x'.repeat(100000));"
                 "for (var i = 0; i < 700; i++) console.log('n' + i);");
        ModHost host;
        host.discover(m_dir->path());
        QVERIFY(host.activate("flood", true));
        const QList<ModLogEntry> lines = host.logs("flood");
        QCOMPARE(lines.size(), ModHost::kMaxLogEntriesPerMod);
        QCOMPARE(lines.last().text, QStringLiteral("n699"));
        QCOMPARE(lines.first().text, QStringLiteral("n200"));

        writeMod(m_dir->path(), "big", "[]", "quarry.log('info', 'x'.repeat(100000));");
        host.discover(m_dir->path());
        QVERIFY(host.activate("big", true));
        QCOMPARE(host.logs("big").first().text.size(), 4096);
    }

    void test_failuresAreLoggedAndTheLogSurvivesThem()
    {
        writeMod(m_dir->path(), "boom", R"(["ui.command"])",
                 "console.log('hello');"
                 "quarry.registerCommand('c', 'C', function () { throw new Error('bang'); });");
        ModHost host;
        host.discover(m_dir->path());
        QVERIFY(host.activate("boom", true));
        QVERIFY(!host.invokeCommand("boom", "c"));
        const QList<ModLogEntry> lines = host.logs("boom");
        QCOMPARE(lines.size(), 2);
        QCOMPARE(lines.at(1).level, ModLogLevel::Error);
        QVERIFY(lines.at(1).text.contains("bang"));

        // Another mod's log is separate; an empty id returns all lines.
        writeMod(m_dir->path(), "other", "[]", "console.log('hi');");
        host.discover(m_dir->path());
        QVERIFY(host.activate("other", true));
        QCOMPARE(host.logs("other").size(), 1);
        QCOMPARE(host.logs().size(), 3);

        QSignalSpy cleared(&host, &ModHost::logsCleared);
        host.clearLogs("boom");
        QVERIFY(host.logs("boom").isEmpty());
        QCOMPARE(host.logs("other").size(), 1);
        QCOMPARE(cleared.count(), 1);

        // A mod that disappears from disk takes its log with it (a running one stays known).
        host.deactivate("other");
        QVERIFY(QDir(m_dir->path() + "/other").removeRecursively());
        host.discover(m_dir->path());
        QVERIFY(host.logs("other").isEmpty());
    }

    void test_aHungModLogsWhyItWasStopped()
    {
        writeMod(m_dir->path(), "hang", "[]", "console.log('start'); while (true) {}");
        ModHost host;
        host.setTimeLimit(std::chrono::milliseconds(200));
        host.discover(m_dir->path());
        QVERIFY(!host.activate("hang", true));
        const QList<ModLogEntry> lines = host.logs("hang");
        QCOMPARE(lines.size(), 2);
        QCOMPARE(lines.last().level, ModLogLevel::Error);
    }

    void test_copyTextNeedsPermissionAndAUserCommand()
    {
        writeMod(m_dir->path(), "cp", R"(["clipboard.write","ui.command"])",
                 "quarry.registerCommand('c', 'Copy', function () { quarry.copyText('# Doc'); });"
                 "try { quarry.copyText('early'); } catch (e) { console.log('refused'); }");
        writeMod(m_dir->path(), "nope", R"(["ui.command"])",
                 "quarry.registerCommand('c', 'Copy', function () { quarry.copyText('x'); });");
        ModHost host;
        host.discover(m_dir->path());
        QSignalSpy copied(&host, &ModHost::clipboardRequested);
        QVERIFY(host.activate("cp", true));
        QTest::qWait(10);
        QCOMPARE(copied.count(), 0); // load time is not a user command
        QCOMPARE(host.logs("cp").first().text, QStringLiteral("refused"));
        QVERIFY(host.invokeCommand("cp", "c"));
        QTRY_COMPARE(copied.count(), 1);
        QCOMPARE(copied.at(0).at(0).toString(), QStringLiteral("cp"));
        QCOMPARE(copied.at(0).at(1).toString(), QStringLiteral("# Doc"));

        QVERIFY(host.activate("nope", true));
        QVERIFY(!host.invokeCommand("nope", "c"));
        QVERIFY(host.disabledReason("nope").contains("clipboard.write"));
        QCOMPARE(copied.count(), 1);
    }

    void test_apiVersionIsTwoAndV1ModsStillLoad()
    {
        QCOMPARE(kModApiVersion, 2);
        QDir().mkpath(m_dir->path() + "/old");
        QFile manifest(m_dir->path() + "/old/mod.json");
        QVERIFY(manifest.open(QIODevice::WriteOnly));
        manifest.write(R"({"id":"old","apiVersion":1,"permissions":["ui.command"]})");
        manifest.close();
        QFile main(m_dir->path() + "/old/main.js");
        QVERIFY(main.open(QIODevice::WriteOnly));
        main.write("quarry.registerCommand('c', 'C', function () {});");
        main.close();
        ModHost host;
        QCOMPARE(host.discover(m_dir->path()), 1);
        QVERIFY(host.activate("old", true));
    }

private:
    std::unique_ptr<QTemporaryDir> m_dir;
};

QTEST_GUILESS_MAIN(TstModHost)
#include "tst_mod_host.moc"
