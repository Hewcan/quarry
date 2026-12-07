// Running the migrations of a connection (H12 phase C): the pending runs, their confirmation,
// the process and its output. Split from migration_controller.cpp.
#include "migration_controller.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>

#include <optional>

namespace quarry::ui {

namespace {

// A hard cap for what a Messages entry or the error detail carries of a process's text.
constexpr int kMaxDetailChars = 2000;

std::optional<MigrationAction> parseAction(const QString &name)
{
    if (name == QLatin1String("run"))
        return MigrationAction::Run;
    if (name == QLatin1String("runAll"))
        return MigrationAction::RunAll;
    if (name == QLatin1String("rollback"))
        return MigrationAction::Rollback;
    if (name == QLatin1String("dryRun"))
        return MigrationAction::DryRun;
    return std::nullopt;
}

QString actionText(MigrationAction action)
{
    switch (action) {
    case MigrationAction::Run:
        return QStringLiteral("run");
    case MigrationAction::RunAll:
        return QStringLiteral("runAll");
    case MigrationAction::Rollback:
        return QStringLiteral("rollback");
    case MigrationAction::DryRun:
        break;
    }
    return QStringLiteral("dryRun");
}

} // namespace

// ---- running migrations (H12 phase C) --------------------------------------------------------

MigrationController::Run &MigrationController::run(const QString &connectionId,
                                                   const QString &database, const QString &name)
{
    Run &r = m_runs[sourceKey(connectionId, database, name)];
    if (r.connectionId.isEmpty()) {
        r.connectionId = connectionId;
        r.database = database.trimmed();
        r.name = name;
    }
    return r;
}

const MigrationController::Run *MigrationController::findRun(const QString &connectionId,
                                                             const QString &database,
                                                             const QString &name) const
{
    const auto it = m_runs.find(sourceKey(connectionId, database, name));
    return it == m_runs.end() ? nullptr : &it->second;
}

MigrationController::Run *MigrationController::findRun(const QString &connectionId,
                                                       const QString &database, const QString &name)
{
    const auto it = m_runs.find(sourceKey(connectionId, database, name));
    return it == m_runs.end() ? nullptr : &it->second;
}

std::optional<ConnectionTarget>
MigrationController::connectionTargetOf(const QString &connectionId, const QString &database) const
{
    if (!m_connections)
        return std::nullopt;
    const auto profile = m_connections->model()->profile(QUuid::fromString(connectionId));
    if (!profile)
        return std::nullopt;
    ConnectionTarget t;
    t.providerId = profile->providerId;
    if (t.providerId == QLatin1String("sqlite")) {
        t.database = profile->values.value(QStringLiteral("file")).toString();
    } else {
        t.host = profile->values.value(QStringLiteral("host")).toString();
        t.port = profile->values.value(QStringLiteral("port")).toInt();
        t.database = profile->values.value(QStringLiteral("database")).toString();
        if (!database.isEmpty()) // the project's database: what artisan must agree with
            t.database = database;
    }
    return t;
}

namespace {

QString hostText(const QString &host, int port)
{
    QString out = host.isEmpty()
        ? QCoreApplication::translate("quarry::ui::MigrationController", "this computer")
        : host;
    if (port > 0 && !host.isEmpty())
        out += QLatin1Char(':') + QString::number(port);
    return out;
}

QString quoted(const QString &arg)
{
    if (!arg.isEmpty() && !arg.contains(QLatin1Char(' ')) && !arg.contains(QLatin1Char('"')))
        return arg;
    QString escaped = arg;
    escaped.replace(QLatin1Char('"'), QStringLiteral("\\\""));
    return QLatin1Char('"') + escaped + QLatin1Char('"');
}

} // namespace

QString MigrationController::commandText(const QString &program, const QStringList &args)
{
    QStringList parts { quoted(QDir::toNativeSeparators(program)) };
    for (const QString &a : args)
        parts.append(quoted(a));
    return parts.join(QLatin1Char(' '));
}

QVariantMap MigrationController::canRun(const QString &connectionId, const QString &database,
                                        const QString &name) const
{
    const auto no = [](const QString &reason) {
        return QVariantMap { { QStringLiteral("ok"), false },
                             { QStringLiteral("reason"), reason } };
    };
    const QString scope = scopeKey(connectionId, database);
    const auto settings = m_settings.constFind(scope);
    if (settings == m_settings.cend())
        return no(tr("This database has no migrations configured."));
    if (entryOf(connectionId, database, name).value(QStringLiteral("state")).toString()
        == QLatin1String("orphan"))
        return no(tr("This migration has no file in the folder, so there is nothing to run."));
    if (settings->remote)
        return no(tr("Running migrations is not available for remote SSH folders yet."));
    if (!m_connections || !m_connections->tree()->connectedIds().contains(connectionId))
        return no(tr("Connect to the database first: the migration is checked against it."));
    if (m_active.contains(scope))
        return no(tr("Another migration action is in progress on this database."));
    if (MigrationRunner::arguments(*settings, name, MigrationAction::DryRun).isEmpty())
        return no(tr("That is not a valid migration name."));
    if (const auto env = MigrationRunner::resolve(*settings); !env)
        return no(env.error().message);
    return { { QStringLiteral("ok"), true }, { QStringLiteral("reason"), QString() } };
}

QVariantMap MigrationController::canRunAction(const QString &connectionId, const QString &database,
                                              const QString &name, const QString &action) const
{
    QVariantMap base = canRun(connectionId, database, name);
    if (!base.value(QStringLiteral("ok")).toBool())
        return base;
    const auto no = [](const QString &reason) {
        return QVariantMap { { QStringLiteral("ok"), false },
                             { QStringLiteral("reason"), reason } };
    };
    const auto parsed = parseAction(action);
    if (!parsed)
        return no(tr("Unknown migration action."));
    const QString state
        = entryOf(connectionId, database, name).value(QStringLiteral("state")).toString();
    if (*parsed == MigrationAction::Run && state == QLatin1String("applied"))
        return no(tr("This migration is already applied."));
    if (*parsed == MigrationAction::Rollback && state == QLatin1String("pending"))
        return no(tr("This migration is pending and has not been applied yet."));
    if (*parsed == MigrationAction::RunAll && pendingOf(connectionId, database) == 0)
        return no(tr("There are no pending migrations to run."));
    return { { QStringLiteral("ok"), true }, { QStringLiteral("reason"), QString() } };
}

void MigrationController::changed(const QString &key)
{
    const auto it = m_runs.find(key);
    if (it != m_runs.end())
        emit runChanged(it->second.connectionId, it->second.database, it->second.name);
}

void MigrationController::say(Run &r, const QString &kind, const QString &type, const QString &text,
                              const QString &detail)
{
    if (r.messages)
        r.messages->append({ kind, type, text, detail, 0, 0 });
}

void MigrationController::addLine(Run &r, const QString &text, bool isError)
{
    if (r.lines.size() >= kMaxOutputLines) {
        if (!r.truncated) {
            r.truncated = true;
            say(r, QStringLiteral("notice"), tr("Notice"),
                tr("Only the first %1 lines of the output are shown.").arg(kMaxOutputLines));
        }
        return;
    }
    r.lines.append(text);
    if (isError) {
        r.errorTail.append(text);
        if (r.errorTail.size() > 5)
            r.errorTail.removeFirst();
    }
    say(r, isError ? QStringLiteral("stderr") : QStringLiteral("output"),
        isError ? QStringLiteral("stderr") : tr("Output"), text);
}

void MigrationController::beginRun(Run &r, MigrationAction action)
{
    r.state = QStringLiteral("checking");
    r.action = actionText(action);
    r.message = tr("Checking the database…");
    r.detail.clear();
    r.warning.clear();
    r.why.clear();
    r.exitCode = -1;
    r.cancelled = false;
    r.truncated = false;
    r.lines.clear();
    r.errorTail.clear();
    r.request = 0;
    r.executing = false;
    r.confirmed = false;
    r.targetKnown = false;
    r.target = {};
    r.settings = m_settings.value(scopeKey(r.connectionId, r.database));
    if (r.messages)
        r.messages->clear();
}

void MigrationController::finishRun(const QString &key, const QString &state,
                                    const QString &message, const QString &detail)
{
    const auto it = m_runs.find(key);
    if (it == m_runs.end())
        return;
    Run &r = it->second;
    r.state = state;
    r.message = message;
    r.detail = detail;
    r.request = 0;
    const QString scope = scopeKey(r.connectionId, r.database);
    if (m_active.value(scope) == key)
        m_active.remove(scope);
    changed(key);
}

bool MigrationController::start(const QString &connectionId, const QString &database,
                                const QString &name, const QString &action)
{
    const auto parsed = parseAction(action);
    if (!parsed
        || !canRunAction(connectionId, database, name, action).value(QStringLiteral("ok")).toBool())
        return false;
    const QString key = sourceKey(connectionId, database, name);
    Run &r = run(connectionId, database, name);
    beginRun(r, *parsed);
    m_active.insert(scopeKey(connectionId, database), key);
    m_immediate.reset();
    // Read-only: what database would artisan use? Nothing else happens before this answers.
    const quint64 id = m_runner.resolveTarget(r.settings);
    if (id == 0) {
        const QString why = m_immediate ? m_immediate->message : tr("PHP could not be started.");
        say(r, QStringLiteral("error"), tr("Error"), why,
            m_immediate ? m_immediate->detail.left(kMaxDetailChars) : QString());
        finishRun(key, QStringLiteral("failed"), why,
                  m_immediate ? m_immediate->detail.left(kMaxDetailChars) : QString());
        return true;
    }
    r.request = id;
    m_steps.insert(id, key);
    changed(key);
    return true;
}

void MigrationController::onTargetResolved(quint64 id, const ArtisanTarget &target)
{
    const QString key = m_steps.take(id);
    const auto it = m_runs.find(key);
    if (key.isEmpty() || it == m_runs.end() || it->second.executing)
        return;
    Run &r = it->second;
    r.request = 0;
    r.target = target;
    r.targetKnown = true;
    const auto connection = connectionTargetOf(r.connectionId, r.database);
    QString why;
    const bool same = connection && sameDatabase(target, *connection, &why);
    if (!connection)
        why = tr("The connection is no longer available.");
    const QString database = target.database;
    const QString host = target.driver == QLatin1String("sqlite")
        ? tr("this computer")
        : hostText(target.host, target.port);

    if (r.action == QLatin1String("dryRun")) {
        if (!same) {
            r.warning = tr("This dry run would use database %1 on host %2, not the one of this "
                           "connection.")
                            .arg(database, host);
            say(r, QStringLiteral("notice"), tr("Warning"), r.warning, why);
        }
        execute(key, r);
        return;
    }
    if (!same) {
        r.why = why;
        const QString message
            = tr("Nothing was run: the database artisan uses is not the one of this connection.");
        say(r, QStringLiteral("error"), tr("Error"), message, why);
        finishRun(key, QStringLiteral("blocked"), message, why);
        return;
    }
    r.state = QStringLiteral("awaitingConfirm");
    r.message = tr("Waiting for confirmation");
    changed(key);
}

void MigrationController::confirm(const QString &connectionId, const QString &database,
                                  const QString &name)
{
    Run *r = findRun(connectionId, database, name);
    if (r == nullptr || r->state != QLatin1String("awaitingConfirm")
        || r->action == QLatin1String("dryRun"))
        return;
    r->confirmed = true;
    execute(sourceKey(connectionId, database, name), *r);
}

void MigrationController::decline(const QString &connectionId, const QString &database,
                                  const QString &name)
{
    Run *r = findRun(connectionId, database, name);
    if (r == nullptr || r->state != QLatin1String("awaitingConfirm"))
        return;
    say(*r, QStringLiteral("cancelled"), tr("Cancelled"),
        tr("Nothing was run: it was not confirmed."));
    finishRun(sourceKey(connectionId, database, name), QStringLiteral("idle"), QString());
}

// The only place that starts a migration. Run and Rollback get here from confirm() alone.
void MigrationController::execute(const QString &key, Run &r)
{
    const auto action = parseAction(r.action);
    if (!action || (*action != MigrationAction::DryRun && !r.confirmed))
        return;
    r.executing = true;
    r.state = QStringLiteral("running");
    r.message = tr("Running…");
    m_immediate.reset();
    const QStringList args = MigrationRunner::arguments(r.settings, r.name, *action);
    say(r, QStringLiteral("notice"), tr("Command"),
        commandText(r.settings.phpPath.isEmpty() ? QStringLiteral("php") : r.settings.phpPath,
                    args));
    const quint64 id = m_runner.execute(r.settings, r.name, *action);
    if (id == 0) {
        const QString why = m_immediate ? m_immediate->message : tr("PHP could not be started.");
        const QString detail = m_immediate ? m_immediate->detail.left(kMaxDetailChars) : QString();
        say(r, QStringLiteral("error"), tr("Error"), why, detail);
        finishRun(key, QStringLiteral("failed"), why, detail);
        return;
    }
    r.request = id;
    m_steps.insert(id, key);
    changed(key);
}

void MigrationController::onRunnerFailed(quint64 id, const Error &error)
{
    if (id == 0) {
        m_immediate = error; // inside start() or execute(), which report it
        return;
    }
    const QString key = m_steps.take(id);
    const auto it = m_runs.find(key);
    if (key.isEmpty() || it == m_runs.end())
        return;
    Run &r = it->second;
    const QString detail
        = (error.detail.isEmpty() ? error.message
                                  : error.message + QLatin1Char('\n') + error.detail)
              .left(kMaxDetailChars);
    if (!r.executing) {
        if (r.action == QLatin1String("dryRun")) {
            // A dry run changes nothing: it goes on, and says that it could not compare.
            r.warning = tr("The database artisan uses could not be verified.");
            say(r, QStringLiteral("notice"), tr("Warning"), r.warning, detail);
            execute(key, r);
            return;
        }
        const QString message
            = tr("The database artisan uses could not be verified, so nothing was run.");
        say(r, QStringLiteral("error"), tr("Error"), message, detail);
        finishRun(key, QStringLiteral("blocked"), message, detail);
        return;
    }
    say(r, QStringLiteral("error"), tr("Error"), error.message, error.detail.left(kMaxDetailChars));
    finishRun(key, QStringLiteral("failed"), error.message, error.detail.left(kMaxDetailChars));
    if (r.action != QLatin1String("dryRun"))
        inspect(r.connectionId, r.database); // it may have changed something before failing
}

void MigrationController::onRunnerOutput(quint64 id, const QString &text, bool isError)
{
    const auto it = m_runs.find(m_steps.value(id));
    if (it != m_runs.end() && it->second.executing)
        addLine(it->second, text, isError);
}

void MigrationController::onRunnerFinished(quint64 id, int exitCode)
{
    const QString key = m_steps.take(id);
    const auto it = m_runs.find(key);
    if (key.isEmpty() || it == m_runs.end())
        return;
    Run &r = it->second;
    r.exitCode = exitCode;
    if (exitCode == 0) {
        say(r, QStringLiteral("statement"), tr("Finished"), tr("Finished"));
        finishRun(key, QStringLiteral("done"), tr("Finished"));
    } else {
        const QString message = tr("Failed with exit code %1").arg(exitCode);
        const QString detail = r.errorTail.join(QLatin1Char('\n'));
        say(r, QStringLiteral("error"), tr("Error"), message, detail);
        finishRun(key, QStringLiteral("failed"), message, detail);
    }
    // What the migration did (or did not) is in the table now: read it again for the tree and tab.
    if (r.action != QLatin1String("dryRun"))
        inspect(r.connectionId, r.database);
}

void MigrationController::onRunnerCancelled(quint64 id)
{
    const QString key = m_steps.take(id);
    const auto it = m_runs.find(key);
    if (key.isEmpty() || it == m_runs.end())
        return;
    Run &r = it->second;
    r.cancelled = true;
    const bool changesDatabase = r.executing && r.action != QLatin1String("dryRun");
    const QString message = changesDatabase
        ? tr("Cancelled. The database may be left half migrated.")
        : tr("Cancelled");
    say(r, QStringLiteral("cancelled"), tr("Cancelled"), message);
    finishRun(key, QStringLiteral("failed"), message);
    if (changesDatabase)
        inspect(r.connectionId, r.database);
}

void MigrationController::cancel(const QString &connectionId, const QString &database,
                                 const QString &name)
{
    Run *r = findRun(connectionId, database, name);
    if (r == nullptr)
        return;
    if (r->state == QLatin1String("awaitingConfirm"))
        decline(connectionId, database, name);
    else if ((r->state == QLatin1String("checking") || r->state == QLatin1String("running"))
             && r->request != 0)
        m_runner.cancel(r->request); // cancelled(id) follows
}

QVariantMap MigrationController::targetMap(const Run &r) const
{
    QVariantMap target { { QStringLiteral("known"), r.targetKnown } };
    if (r.targetKnown) {
        target.insert(QStringLiteral("driver"), r.target.driver);
        target.insert(QStringLiteral("name"), r.target.connectionName);
        target.insert(QStringLiteral("database"), r.target.database);
        target.insert(QStringLiteral("host"),
                      r.target.driver == QLatin1String("sqlite")
                          ? tr("this computer")
                          : hostText(r.target.host, r.target.port));
    }
    return target;
}

QVariantMap MigrationController::runOf(const QString &connectionId, const QString &database,
                                       const QString &name) const
{
    QVariantMap out { { QStringLiteral("state"), QStringLiteral("idle") },
                      { QStringLiteral("action"), QString() },
                      { QStringLiteral("message"), QString() },
                      { QStringLiteral("detail"), QString() },
                      { QStringLiteral("warning"), QString() },
                      { QStringLiteral("why"), QString() },
                      { QStringLiteral("exitCode"), -1 },
                      { QStringLiteral("cancelled"), false },
                      { QStringLiteral("output"), QString() },
                      { QStringLiteral("lines"), 0 },
                      { QStringLiteral("truncated"), false },
                      { QStringLiteral("target"),
                        QVariantMap { { QStringLiteral("known"), false } } },
                      { QStringLiteral("connection"), QVariantMap() } };
    const Run *r = findRun(connectionId, database, name);
    if (r == nullptr)
        return out;
    out[QStringLiteral("state")] = r->state;
    out[QStringLiteral("action")] = r->action;
    out[QStringLiteral("message")] = r->message;
    out[QStringLiteral("detail")] = r->detail;
    out[QStringLiteral("warning")] = r->warning;
    out[QStringLiteral("why")] = r->why;
    out[QStringLiteral("exitCode")] = r->exitCode;
    out[QStringLiteral("cancelled")] = r->cancelled;
    out[QStringLiteral("output")] = r->lines.join(QLatin1Char('\n'));
    out[QStringLiteral("lines")] = static_cast<int>(r->lines.size());
    out[QStringLiteral("truncated")] = r->truncated;
    out[QStringLiteral("target")] = targetMap(*r);
    if (const auto c = connectionTargetOf(connectionId, database)) {
        out[QStringLiteral("connection")] = QVariantMap {
            { QStringLiteral("database"), c->database },
            { QStringLiteral("host"),
              c->providerId == QLatin1String("sqlite") ? tr("this computer")
                                                       : hostText(c->host, c->port) },
        };
    }
    return out;
}

QVariantMap MigrationController::confirmationOf(const QString &connectionId,
                                                const QString &database, const QString &name) const
{
    QVariantMap out;
    const Run *r = findRun(connectionId, database, name);
    const auto action = r != nullptr ? parseAction(r->action) : std::nullopt;
    if (!action || !m_connections)
        return out;
    const auto profile = m_connections->model()->profile(QUuid::fromString(connectionId));
    const auto connection = connectionTargetOf(connectionId, database);
    if (!profile || !connection)
        return out;
    const bool rollback = *action == MigrationAction::Rollback;
    const bool runAll = *action == MigrationAction::RunAll;
    const QString dbName = connection->database;
    // What to type on a production connection: the database name, or the file name for SQLite
    // (a whole path is no name to type).
    QString word
        = connection->providerId == QLatin1String("sqlite") ? QFileInfo(dbName).fileName() : dbName;
    if (word.isEmpty())
        word = profile->name;
    const QStringList args = MigrationRunner::arguments(r->settings, name, *action);
    const int pending = pendingOf(connectionId, database);
    const QString displayName = runAll
        ? (pending > 0 ? tr("All pending migrations (%n)", nullptr, pending)
                       : tr("All pending migrations"))
        : name;
    out.insert(QStringLiteral("action"), r->action);
    out.insert(QStringLiteral("title"),
               rollback     ? tr("Roll back migration")
                   : runAll ? tr("Run all pending migrations")
                            : tr("Run migration"));
    out.insert(QStringLiteral("confirmText"),
               rollback     ? tr("Roll back")
                   : runAll ? tr("Run all pending")
                            : tr("Run"));
    out.insert(QStringLiteral("name"), displayName);
    out.insert(QStringLiteral("connectionName"), profile->name);
    out.insert(QStringLiteral("production"), profile->production);
    out.insert(QStringLiteral("server"), ConnectionListModel::summaryOf(*profile));
    out.insert(QStringLiteral("database"), dbName);
    out.insert(QStringLiteral("host"),
               connection->providerId == QLatin1String("sqlite")
                   ? tr("this computer")
                   : hostText(connection->host, connection->port));
    out.insert(QStringLiteral("typeToConfirm"), word);
    out.insert(
        QStringLiteral("phrase"),
        tr("This runs php artisan from your project: it executes your project's PHP code and "
           "changes the database."));
    out.insert(QStringLiteral("rollbackNote"),
               rollback ? tr("Laravel only rolls back migrations of the latest batch; if this one "
                             "is not in it, nothing happens.")
                        : QString());
    out.insert(
        QStringLiteral("command"),
        commandText(r->settings.phpPath.isEmpty() ? QStringLiteral("php") : r->settings.phpPath,
                    args));
    const auto env = MigrationRunner::resolve(r->settings);
    out.insert(QStringLiteral("workingDirectory"),
               env ? QDir::toNativeSeparators(env->projectRoot) : QString());
    return out;
}

void MigrationController::setMessages(const QString &connectionId, const QString &database,
                                      const QString &name, QueryMessagesModel *messages)
{
    // NOLINTNEXTLINE(clang-analyzer-cplusplus.NewDelete): QPointer false positive
    run(connectionId, database, name).messages = messages;
}

bool MigrationController::isBusy(const QString &connectionId, const QString &database) const
{
    return m_active.contains(scopeKey(connectionId, database));
}

bool MigrationController::isRunning(const QString &connectionId, const QString &database,
                                    const QString &name) const
{
    const Run *r = findRun(connectionId, database, name);
    return r != nullptr
        && (r->state == QLatin1String("checking") || r->state == QLatin1String("running"));
}

bool MigrationController::anyRunning() const
{
    return std::ranges::any_of(m_runs, [](const auto &entry) {
        return entry.second.state == QLatin1String("checking")
            || entry.second.state == QLatin1String("running");
    });
}

void MigrationController::cancelAll()
{
    for (auto &entry : m_runs) {
        const Run &r = entry.second;
        if (r.state == QLatin1String("checking") || r.state == QLatin1String("running")
            || r.state == QLatin1String("awaitingConfirm"))
            cancel(r.connectionId, r.database, r.name);
    }
}

} // namespace quarry::ui
