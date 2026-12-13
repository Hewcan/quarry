#include "mod_tools.h"
#include "quarry/cli/cli.h"
#include "quarry/mods/mod_manifest.h"

#include <QtTest>

using namespace quarry::cli;
using quarry::mods::kModApiVersion;

namespace {

void write(const QString &path, const QByteArray &data)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write(data);
}

QString readAll(const QString &path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()) : QString();
}

// A mod folder with a manifest (permissions and apiVersion given) and the script.
QString makeMod(const QString &root, const QString &id, const QString &permissions,
                const QByteArray &script, int apiVersion = 2)
{
    const QString dir = root + QLatin1Char('/') + id;
    write(dir + "/mod.json",
          QStringLiteral(R"({"id":"%1","name":"%1","apiVersion":%2,"permissions":%3})")
              .arg(id)
              .arg(apiVersion)
              .arg(permissions)
              .toUtf8());
    write(dir + "/main.js", script);
    return dir;
}

bool hasIssue(const ValidationReport &report, bool isError, const QString &fragment)
{
    return std::any_of(report.issues.begin(), report.issues.end(), [&](const ValidationIssue &i) {
        return i.isError == isError && i.message.contains(fragment);
    });
}

struct Output
{
    QString out;
    QString err;
    int code = -1;
};

Output runCommand(const QStringList &args)
{
    Output result;
    QTextStream out(&result.out);
    QTextStream err(&result.err);
    result.code = run(QStringList { QStringLiteral("quarry") } + args, out, err);
    out.flush();
    err.flush();
    return result;
}

} // namespace

class TstCli : public QObject
{
    Q_OBJECT
private slots:
    void init()
    {
        m_dir = std::make_unique<QTemporaryDir>();
        QVERIFY(m_dir->isValid());
        qputenv("QUARRY_CONFIG_DIR", m_dir->filePath("config").toUtf8());
    }

    void cleanup() { qunsetenv("QUARRY_CONFIG_DIR"); }

    void test_whichArgumentsBelongToTheCli()
    {
        QVERIFY(isCliInvocation({ "quarry", "--docs" }));
        QVERIFY(isCliInvocation({ "quarry", "mod", "new", "a" }));
        QVERIFY(isCliInvocation({ "quarry", "--help" }));
        QVERIFY(!isCliInvocation({ "quarry" }));
        QVERIFY(!isCliInvocation({ "quarry", "--smoke" }));
        QVERIFY(!isCliInvocation({ "quarry", "--bench-startup" }));
    }

    void test_docsPrintTheEmbeddedGuideAndItIsTheFileInDocs()
    {
        const Output result = runCommand({ "--docs" });
        QCOMPARE(result.code, 0);
        QVERIFY(result.out.startsWith("# Guía para crear mods"));
        QCOMPARE(result.out, readAll(QStringLiteral(QUARRY_SOURCE_DIR "/docs/AUTHORING.md")));
    }

    void test_guideCoversTheWholeApi()
    {
        const QString guide = guideText();
        QVERIFY(!guide.isEmpty());
        for (quarry::mods::ModPermission permission : quarry::mods::allModPermissions()) {
            QVERIFY2(guide.contains(quarry::mods::modPermissionId(permission)),
                     qPrintable(quarry::mods::modPermissionId(permission)));
        }
        for (const char *call :
             { "registerCommand", "notify", "propose", "copyText", "schema", "results",
               "registerContextAction", "registerShortcut", "registerPanel", "registerTheme", "log",
               "console.log", "apiVersion" }) {
            QVERIFY2(guide.contains(QLatin1String(call)), call);
        }
        QVERIFY(guide.contains(QStringLiteral("la versión actual es **%1**").arg(kModApiVersion)));
    }

    void test_modNewCreatesAValidTestedModAndTheAgentsFile()
    {
        const Output made = runCommand({ "mod", "new", "acme.sql-notes" });
        QCOMPARE(made.code, 0);
        const QString dir = m_dir->filePath("config/mods/acme.sql-notes");
        QVERIFY(QFileInfo(dir + "/mod.json").isFile());
        QVERIFY(QFileInfo(dir + "/main.js").isFile());
        QVERIFY(QFileInfo(dir + "/tests/main.test.js").isFile());
        QVERIFY(readAll(m_dir->filePath("config/AGENTS.md")).startsWith("# Guía"));

        const auto parsed
            = quarry::mods::parseModManifest(readAll(dir + "/mod.json").toUtf8(), dir);
        QVERIFY2(parsed.ok(), qPrintable(parsed.error));
        QCOMPARE(parsed.manifest.id, QStringLiteral("acme.sql-notes"));
        QCOMPARE(parsed.manifest.name, QStringLiteral("Sql notes"));
        QCOMPARE(parsed.manifest.apiVersion, kModApiVersion);

        // The template passes its own checks, with no warnings.
        const ValidationReport report = validateModDirectory(dir);
        QVERIFY(report.ok());
        QCOMPARE(report.warningCount(), 0);
        const Output tested = runCommand({ "mod", "test", dir });
        QCOMPARE(tested.code, 0);
        QVERIFY2(tested.out.contains("ok - main.test.js > hello is a command and notifies"),
                 qPrintable(tested.out));
        QVERIFY(tested.out.contains("ok - command hello"));
        QVERIFY(tested.out.contains("0 failed"));
    }

    void test_modNewNeverOverwrites()
    {
        QCOMPARE(runCommand({ "mod", "new", "acme.one" }).code, 0);
        const QString agents = m_dir->filePath("config/AGENTS.md");
        write(agents, "my own notes");
        write(m_dir->filePath("config/mods/acme.one/main.js"), "// edited");

        const Output again = runCommand({ "mod", "new", "acme.one" });
        QCOMPARE(again.code, 1);
        QVERIFY(again.err.contains("already exists"));
        QCOMPARE(readAll(m_dir->filePath("config/mods/acme.one/main.js")),
                 QStringLiteral("// edited"));

        QCOMPARE(runCommand({ "mod", "new", "acme.two" }).code, 0);
        QCOMPARE(readAll(agents), QStringLiteral("my own notes"));
    }

    void test_modNewRefusesBadIdsAndHonoursDir()
    {
        for (const char *bad : { "Acme", "../x", "a b", "", ".hidden", "x/y" }) {
            QVERIFY2(!createModTemplate(m_dir->path(), QString::fromLatin1(bad)).ok(), bad);
        }
        QCOMPARE(runCommand({ "mod", "new" }).code, 2);
        QCOMPARE(runCommand({ "mod", "new", "a", "--dir" }).code, 2);
        const QString other = m_dir->filePath("elsewhere");
        QCOMPARE(runCommand({ "mod", "new", "acme.x", "--dir", other }).code, 0);
        QVERIFY(QFileInfo(other + "/acme.x/mod.json").isFile());
        QVERIFY(
            !QFileInfo::exists(m_dir->filePath("config/AGENTS.md"))); // only for the config folder
    }

    void test_usageErrors()
    {
        QCOMPARE(runCommand({}).code, 0); // plain help
        QCOMPARE(runCommand({ "--help" }).code, 0);
        QCOMPARE(runCommand({ "mod" }).code, 2);
        QCOMPARE(runCommand({ "mod", "bogus" }).code, 2);
        QCOMPARE(runCommand({ "mod", "validate" }).code, 2);
        QCOMPARE(runCommand({ "mod", "test", "a", "b" }).code, 2);
        QVERIFY(runCommand({ "mod", "bogus" }).err.contains("Quarry command line"));
    }

    void test_validateReportsManifestProblems()
    {
        QVERIFY(hasIssue(validateModDirectory(m_dir->filePath("nope")), true, "not a folder"));

        QDir().mkpath(m_dir->filePath("empty"));
        QVERIFY(hasIssue(validateModDirectory(m_dir->filePath("empty")), true, "mod.json"));

        write(m_dir->filePath("badjson/mod.json"), "{not json");
        QVERIFY(hasIssue(validateModDirectory(m_dir->filePath("badjson")), true, "mod.json"));

        write(m_dir->filePath("unknown/mod.json"), R"({"id":"unknown","permissions":["fly"]})");
        QVERIFY(!validateModDirectory(m_dir->filePath("unknown")).ok());

        write(m_dir->filePath("future/mod.json"), R"({"id":"future","apiVersion":99})");
        const ValidationReport future = validateModDirectory(m_dir->filePath("future"));
        QVERIFY(hasIssue(future, true, "99"));

        write(m_dir->filePath("nomain/mod.json"), R"({"id":"nomain"})");
        QVERIFY(hasIssue(validateModDirectory(m_dir->filePath("nomain")), true, "main.js"));
    }

    void test_validateFindsSyntaxErrorsWithLineNumbersAndNeverRunsTheMod()
    {
        const QString broken = makeMod(m_dir->path(), "broken", "[]", "var a = 1;\nvar b = ;\n");
        const ValidationReport report = validateModDirectory(broken);
        QVERIFY(hasIssue(report, true, "syntax error"));
        QVERIFY(hasIssue(report, true, "line 2"));

        // Parsed, never run: top-level code that would throw is fine.
        const QString inert
            = makeMod(m_dir->path(), "inert", "[]", "throw new Error('must not run');");
        QVERIFY(validateModDirectory(inert).ok());
        // A trailing line comment must not swallow the wrapper.
        QVERIFY(
            validateModDirectory(makeMod(m_dir->path(), "tail", "[]", "var a = 1; // end")).ok());

        const QString badTest = makeMod(m_dir->path(), "badtest", "[]", "");
        write(badTest + "/tests/x.test.js", "test('x', function () {");
        QVERIFY(hasIssue(validateModDirectory(badTest), true, "tests/x.test.js"));
    }

    void test_validateChecksCodeAgainstPermissionsAndApiVersion()
    {
        const QString missing = makeMod(m_dir->path(), "missing", R"(["ui.notify"])",
                                        "quarry.notify('a'); quarry.propose('SELECT 1');");
        const ValidationReport a = validateModDirectory(missing);
        QVERIFY(
            a.ok()); // a missing permission is a warning: the call may be on a path that never runs
        QVERIFY(
            hasIssue(a, false, "quarry.propose() but mod.json does not ask for 'query.propose'"));

        const QString unused = makeMod(m_dir->path(), "unused", R"(["ui.notify","schema.read"])",
                                       "quarry.notify('a');");
        QVERIFY(hasIssue(validateModDirectory(unused), false,
                         "'schema.read' but the code never uses it"));

        const QString v1 = makeMod(m_dir->path(), "v1", R"(["clipboard.write"])",
                                   "quarry.copyText('a'); console.log('x');", 1);
        const ValidationReport b = validateModDirectory(v1);
        QVERIFY(hasIssue(b, false, "quarry.copyText() needs API version 2"));
        QVERIFY(hasIssue(b, false, "console.* needs API version 2"));

        const QString panel = makeMod(m_dir->path(), "panel", R"(["ui.panel"])",
                                      "quarry.registerPanel('p', 'P', 'ui/Missing.qml');");
        QVERIFY(hasIssue(validateModDirectory(panel), false, "ui/Missing.qml"));
        write(panel + "/ui/Missing.qml", "import QtQuick\nItem {}");
        QVERIFY(!hasIssue(validateModDirectory(panel), false, "ui/Missing.qml"));
    }

    void test_validateCommandSetsExitCodes()
    {
        const QString good
            = makeMod(m_dir->path(), "good", R"(["ui.notify"])", "quarry.notify('a');");
        const Output ok = runCommand({ "mod", "validate", good });
        QCOMPARE(ok.code, 0);
        QVERIFY(ok.out.contains("OK: 0 error(s), 0 warning(s)"));
        const QString bad = makeMod(m_dir->path(), "bad", "[]", "var = ;");
        const Output failed = runCommand({ "mod", "validate", bad });
        QCOMPARE(failed.code, 1);
        QVERIFY(failed.out.contains("FAILED"));
    }

    void test_modTestRunsCommandsAndFailsLoudly()
    {
        const QString dir = makeMod(
            m_dir->path(), "boom", R"(["ui.command"])",
            "quarry.registerCommand('ok', 'Ok', function () {});"
            "quarry.registerCommand('bad', 'Bad', function () { throw new Error('bang'); });");
        QString text;
        QTextStream out(&text);
        const TestSummary summary = runModTests(dir, out);
        out.flush();
        QCOMPARE(summary.passed, 2); // activate + command ok
        QCOMPARE(summary.failed, 1);
        QVERIFY(text.contains("ok - command ok"));
        QVERIFY2(text.contains("not ok - command bad: The mod failed: Error: bang"),
                 qPrintable(text));
        QCOMPARE(runCommand({ "mod", "test", dir }).code, 1);
    }

    void test_modTestActivationFailureIsReportedWithTheModsLog()
    {
        const QString dir = makeMod(m_dir->path(), "dead", "[]",
                                    "console.log('starting'); throw new Error('no luck');");
        const Output result = runCommand({ "mod", "test", dir });
        QCOMPARE(result.code, 1);
        QVERIFY2(result.out.contains("not ok - activate: The mod failed: Error: no luck"),
                 qPrintable(result.out));
        QVERIFY(result.out.contains("info: starting"));
    }

    void test_testFilesDriveTheModWithSampleAndCustomData()
    {
        const QString dir = makeMod(
            m_dir->path(), "tables",
            R"(["ui.command","schema.read","results.read","query.propose","clipboard.write","ui.notify"])",
            "quarry.registerCommand('md', 'Markdown', function () {"
            "  var names = quarry.schema().tables.map(function (t) { return t.name; });"
            "  quarry.copyText(names.join(','));"
            "  quarry.propose('SELECT * FROM ' + names[0]);"
            "  quarry.notify(String(quarry.results().rows.length));"
            "  console.warn('done'); });");
        write(dir + "/tests/a.test.js",
              "test('sample data', function () {"
              "  mod.invoke('md');"
              "  assert.equal(mod.copied, ['users,orders,active_users']);"
              "  assert.equal(mod.proposed, ['SELECT * FROM users']);"
              "  assert.equal(mod.notifications, ['2']);"
              "  assert.equal(mod.logs, ['warn: done']);"
              "});"
              "test('custom data', function () {"
              "  mod.setSchema({ tables: [{ name: 'only' }] });"
              "  mod.setResults({ rows: [] });"
              "  mod.invoke('md');"
              "  assert.equal(mod.copied, ['only']);"
              "  assert.equal(mod.notifications, ['0']);"
              "});"
              "test('state does not leak between tests', function () {"
              "  assert.equal(mod.copied, []);"
              "  assert.equal(mod.commands(), ['md']);"
              "});"
              "test('assert.throws', function () {"
              "  assert.throws(function () { mod.invoke('nope'); });"
              "});");
        QString text;
        QTextStream out(&text);
        const TestSummary summary = runModTests(dir, out);
        out.flush();
        QVERIFY2(summary.failed == 0, qPrintable(text));
        QCOMPARE(summary.passed, 1 + 1 + 4); // activate, command md, four tests
    }

    void test_aFailingAssertionIsAFailedTest()
    {
        const QString dir = makeMod(m_dir->path(), "wrong", R"(["ui.command"])",
                                    "quarry.registerCommand('c', 'C', function () {});");
        write(dir + "/tests/x.test.js",
              "test('fails', function () { assert.equal(1, 2, 'numbers'); });"
              "test('passes', function () { assert(true); });");
        write(dir + "/tests/y.test.js", "this is not javascript (");
        QString text;
        QTextStream out(&text);
        const TestSummary summary = runModTests(dir, out);
        out.flush();
        QVERIFY2(text.contains("not ok - x.test.js > fails: numbers: expected 2 but got 1"),
                 qPrintable(text));
        QVERIFY(text.contains("ok - x.test.js > passes"));
        QVERIFY(text.contains("not ok - load tests/y.test.js"));
        QCOMPARE(summary.failed, 2);
    }

    void test_modTestOnAFolderThatIsNotAMod()
    {
        QDir().mkpath(m_dir->filePath("plain"));
        const Output result = runCommand({ "mod", "test", m_dir->filePath("plain") });
        QCOMPARE(result.code, 1);
        QVERIFY(result.out.contains("not ok - load the manifest"));
    }

private:
    std::unique_ptr<QTemporaryDir> m_dir;
};

QTEST_GUILESS_MAIN(TstCli)
#include "tst_cli.moc"
