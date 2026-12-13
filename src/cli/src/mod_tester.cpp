#include "mod_tools.h"
#include "quarry/mods/mod_host.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJSEngine>
#include <QJSValueIterator>
#include <QTextStream>

namespace quarry::cli {

using namespace quarry::mods;

QVariantMap sampleSchema()
{
    const auto column
        = [](const QString &name, const QString &type, bool primaryKey, bool nullable) {
              return QVariantMap { { QStringLiteral("name"), name },
                                   { QStringLiteral("type"), type },
                                   { QStringLiteral("primaryKey"), primaryKey },
                                   { QStringLiteral("nullable"), nullable } };
          };
    const auto table = [](const QString &name, const QString &kind, const QVariantList &columns) {
        return QVariantMap { { QStringLiteral("schema"), QStringLiteral("main") },
                             { QStringLiteral("name"), name },
                             { QStringLiteral("kind"), kind },
                             { QStringLiteral("columns"), columns } };
    };
    return {
        { QStringLiteral("tables"),
          QVariantList {
              table(QStringLiteral("users"), QStringLiteral("table"),
                    { column(QStringLiteral("id"), QStringLiteral("INTEGER"), true, false),
                      column(QStringLiteral("name"), QStringLiteral("TEXT"), false, false),
                      column(QStringLiteral("email"), QStringLiteral("TEXT"), false, true) }),
              table(QStringLiteral("orders"), QStringLiteral("table"),
                    { column(QStringLiteral("id"), QStringLiteral("INTEGER"), true, false),
                      column(QStringLiteral("user_id"), QStringLiteral("INTEGER"), false, false),
                      column(QStringLiteral("total"), QStringLiteral("REAL"), false, false) }),
              table(QStringLiteral("active_users"), QStringLiteral("view"),
                    { column(QStringLiteral("id"), QStringLiteral("INTEGER"), false, true) }),
          } }
    };
}

QVariantMap sampleResults()
{
    return { { QStringLiteral("columns"),
               QStringList { QStringLiteral("id"), QStringLiteral("name") } },
             { QStringLiteral("rows"),
               QVariantList { QVariantList { 1, QStringLiteral("Ada") },
                              QVariantList { 2, QStringLiteral("Grace") } } },
             { QStringLiteral("truncated"), false } };
}

namespace {

// The `mod` object that test files see. It never runs anything on its own: every call goes
// through ModHost exactly as the app would do it after the user chose a command.
class ModTestBridge : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QStringList notifications READ notifications)
    Q_PROPERTY(QStringList proposed READ proposed)
    Q_PROPERTY(QStringList copied READ copied)
    Q_PROPERTY(QStringList logs READ logs)
public:
    ModTestBridge(ModHost *host, QString modId, QObject *parent = nullptr)
        : QObject(parent)
        , m_host(host)
        , m_modId(std::move(modId))
    {
        connect(host, &ModHost::notification, this,
                [this](const QString &, const QString &text) { m_notifications.append(text); });
        connect(host, &ModHost::queryProposed, this,
                [this](const QString &, const QString &sql) { m_proposed.append(sql); });
        connect(host, &ModHost::clipboardRequested, this,
                [this](const QString &, const QString &text) { m_copied.append(text); });
        connect(host, &ModHost::logged, this, [this](const QString &, const ModLogEntry &entry) {
            static const char *const names[] = { "info", "warn", "error" };
            m_logs.append(QStringLiteral("%1: %2").arg(
                QLatin1String(names[static_cast<int>(entry.level)]), entry.text));
        });
    }

    [[nodiscard]] QStringList notifications() const { return m_notifications; }
    [[nodiscard]] QStringList proposed() const { return m_proposed; }
    [[nodiscard]] QStringList copied() const { return m_copied; }
    [[nodiscard]] QStringList logs() const { return m_logs; }

    // Back to a freshly activated mod with empty collectors. False (and `error`) if it fails.
    bool fresh(QString *error)
    {
        m_notifications.clear();
        m_proposed.clear();
        m_copied.clear();
        m_logs.clear();
        m_host->setSchemaProvider([] { return QVariant(sampleSchema()); });
        m_host->setResultsProvider([] { return QVariant(sampleResults()); });
        m_host->deactivate(m_modId);
        const bool ok = m_host->activate(m_modId, true);
        QCoreApplication::processEvents();
        if (!ok) {
            *error = m_host->lastError();
            if (!m_logs.isEmpty()) {
                *error += QStringLiteral(" [log: %1]").arg(m_logs.join(QStringLiteral(" | ")));
            }
        }
        return ok;
    }

    Q_INVOKABLE QStringList commands() const
    {
        QStringList ids;
        for (const ModCommand &command : m_host->commands()) {
            ids.append(command.id);
        }
        return ids;
    }
    Q_INVOKABLE QStringList contextActions() const
    {
        QStringList ids;
        for (const ModContextAction &action : m_host->contextActions()) {
            ids.append(action.id);
        }
        return ids;
    }
    // The themes the mod registered: [{ id, name, tokens: { token: '#rrggbb' } }].
    Q_INVOKABLE QVariantList themes() const
    {
        QVariantList list;
        for (const ModTheme &theme : m_host->themes()) {
            list.append(QVariantMap { { QStringLiteral("id"), theme.id },
                                      { QStringLiteral("name"), theme.name },
                                      { QStringLiteral("tokens"), theme.tokens } });
        }
        return list;
    }
    Q_INVOKABLE void invoke(const QString &commandId)
    {
        finish(m_host->invokeCommand(m_modId, commandId));
    }
    Q_INVOKABLE void invokeContextAction(const QString &actionId)
    {
        finish(m_host->invokeContextAction(m_modId, actionId));
    }
    Q_INVOKABLE void setSchema(const QVariant &schema)
    {
        m_host->setSchemaProvider([schema] { return schema; });
    }
    Q_INVOKABLE void setResults(const QVariant &results)
    {
        m_host->setResultsProvider([results] { return results; });
    }

private:
    // Signals reach us queued: let them in before the test looks at the collectors.
    void finish(bool ok)
    {
        QCoreApplication::processEvents();
        if (!ok) {
            if (QJSEngine *engine = qjsEngine(this)) {
                engine->throwError(m_host->lastError());
            }
        }
    }

    ModHost *m_host;
    QString m_modId;
    QStringList m_notifications;
    QStringList m_proposed;
    QStringList m_copied;
    QStringList m_logs;
};

const char *const kPrelude = R"JS(
var __tests = [];
function test(name, fn) { __tests.push({ name: String(name), fn: fn }); }
function assert(condition, message) {
    if (!condition) throw new Error(message || 'assertion failed');
}
assert.equal = function (actual, expected, message) {
    if (actual !== expected && JSON.stringify(actual) !== JSON.stringify(expected)) {
        throw new Error((message ? message + ': ' : '') + 'expected ' + JSON.stringify(expected)
                        + ' but got ' + JSON.stringify(actual));
    }
};
assert.throws = function (fn, message) {
    var threw = false;
    try { fn(); } catch (e) { threw = true; }
    if (!threw) throw new Error(message || 'expected the call to throw');
};
)JS";

QString describe(const QJSValue &error)
{
    const int line = error.property(QStringLiteral("lineNumber")).toInt();
    const QString message
        = error.isError() ? error.property(QStringLiteral("message")).toString() : error.toString();
    return line > 0 ? QStringLiteral("%1 (line %2)").arg(message).arg(line) : message;
}

void report(QTextStream &out, TestSummary &summary, bool ok, const QString &name,
            const QString &detail = {})
{
    ok ? ++summary.passed : ++summary.failed;
    out << (ok ? "ok - " : "not ok - ") << name;
    if (!detail.isEmpty()) {
        out << ": " << detail;
    }
    out << '\n';
}

} // namespace

TestSummary runModTests(const QString &directory, QTextStream &out)
{
    TestSummary summary;
    const QDir dir(QDir(directory).absolutePath());
    // `discover` scans a folder of mods, so give it the parent and pick ours out by path.
    ModHost host;
    QDir parent = dir;
    if (!parent.cdUp()) {
        report(out, summary, false, QStringLiteral("find the mod"),
               QStringLiteral("no parent folder"));
        return summary;
    }
    host.discover(parent.absolutePath());
    QString modId;
    for (const ModManifest &manifest : host.mods()) {
        if (QDir(manifest.directory).canonicalPath() == dir.canonicalPath()) {
            modId = manifest.id;
        }
    }
    if (modId.isEmpty()) {
        QString why
            = QStringLiteral("no valid mod.json in %1").arg(QDir::toNativeSeparators(dir.path()));
        for (const QString &problem : host.problems()) {
            if (problem.startsWith(dir.dirName() + QLatin1Char(':'))) {
                why = problem;
            }
        }
        report(out, summary, false, QStringLiteral("load the manifest"), why);
        return summary;
    }
    ModTestBridge bridge(&host, modId);
    QString error;
    if (!bridge.fresh(&error)) {
        report(out, summary, false, QStringLiteral("activate"), error);
        return summary; // nothing else can run
    }
    report(out, summary, true, QStringLiteral("activate"));

    // Every command and context action must run without throwing, with sample data.
    const QStringList commandIds = bridge.commands();
    for (const QString &id : commandIds) {
        const bool ready = bridge.fresh(&error);
        const bool ran = ready && host.invokeCommand(modId, id);
        QCoreApplication::processEvents();
        report(out, summary, ran, QStringLiteral("command %1").arg(id),
               ran ? QString() : (ready ? host.lastError() : error));
    }
    const QStringList actionIds = bridge.contextActions();
    for (const QString &id : actionIds) {
        const bool ready = bridge.fresh(&error);
        const bool ran = ready && host.invokeContextAction(modId, id);
        QCoreApplication::processEvents();
        report(out, summary, ran, QStringLiteral("context action %1").arg(id),
               ran ? QString() : (ready ? host.lastError() : error));
    }

    // tests/*.test.js: each `test()` starts from a freshly activated mod.
    // shortcut: no time limit on test code itself (only on the mod's); add one if runaway tests
    // become a problem.
    const QDir testsDir(dir.filePath(QStringLiteral("tests")));
    const QStringList files
        = testsDir.entryList({ QStringLiteral("*.test.js") }, QDir::Files, QDir::Name);
    for (const QString &file : files) {
        QFile source(testsDir.filePath(file));
        if (!source.open(QIODevice::ReadOnly)) {
            report(out, summary, false, QStringLiteral("read tests/%1").arg(file));
            continue;
        }
        QJSEngine engine;
        QJSEngine::setObjectOwnership(&bridge, QJSEngine::CppOwnership);
        engine.globalObject().setProperty(QStringLiteral("mod"), engine.newQObject(&bridge));
        engine.evaluate(QString::fromLatin1(kPrelude));
        const QJSValue loaded
            = engine.evaluate(QString::fromUtf8(source.readAll()), QStringLiteral("tests/") + file);
        if (loaded.isError()) {
            report(out, summary, false, QStringLiteral("load tests/%1").arg(file),
                   describe(loaded));
            continue;
        }
        const QJSValue tests = engine.globalObject().property(QStringLiteral("__tests"));
        const int count = tests.property(QStringLiteral("length")).toInt();
        for (int i = 0; i < count; ++i) {
            const QJSValue entry = tests.property(static_cast<quint32>(i));
            const QString name = QStringLiteral("%1 > %2").arg(
                file, entry.property(QStringLiteral("name")).toString());
            if (!bridge.fresh(&error)) {
                report(out, summary, false, name, error);
                continue;
            }
            const QJSValue result = entry.property(QStringLiteral("fn")).call();
            report(out, summary, !result.isError(), name,
                   result.isError() ? describe(result) : QString());
        }
    }
    return summary;
}

} // namespace quarry::cli

#include "mod_tester.moc"
