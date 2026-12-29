// Running a statement of the QueryController: the request, its confirmation, the connection, the
// result and its cancellation. Split from query_controller.cpp.
#include "connection_controller.h"
#include "editor_tabs_model.h"
#include "history_model.h"
#include "query_controller.h"
#include "query_controller_text.h"

#include <quarry/sql_safety.h>
#include <quarry/sql_variables.h>

#include <QClipboard>
#include <QGuiApplication>
#include <QMetaObject>
#include <QRegularExpression>
#include <QTimer>

#include <algorithm>
#include <memory>

namespace quarry::ui {

namespace {

// An EXPLAIN returns a handful of rows (a JSON engine, one): this many are asked for at once.
constexpr int kExplainFetchRows = 100000;

QString toId(const QUuid &id)
{
    return id.toString(QUuid::WithoutBraces);
}

QString riskText(SqlRisk risk)
{
    switch (risk) {
    case SqlRisk::UpdateWithoutWhere:
        return QueryController::tr("UPDATE without WHERE");
    case SqlRisk::DeleteWithoutWhere:
        return QueryController::tr("DELETE without WHERE");
    case SqlRisk::Drop:
        return QueryController::tr("DROP on a production connection");
    case SqlRisk::Truncate:
        return QueryController::tr("TRUNCATE on a production connection");
    case SqlRisk::None:
        break;
    }
    return {};
}

// A double keeps this many decimal digits exactly; a longer number is sent as text.
constexpr qsizetype kExactDigits = 15;

bool isMysql(const QString &providerId)
{
    return providerId == QLatin1String("mysql");
}

bool isMssql(const QString &providerId)
{
    return providerId == QLatin1String("mssql");
}

// What the user typed for a variable (see provideVariables()).
QVariant variableValue(const QString &text)
{
    const QString t = text.trimmed();
    if (t.size() >= 2 && t.startsWith(QLatin1Char('\'')) && t.endsWith(QLatin1Char('\'')))
        return t.mid(1, t.size() - 2).replace(QLatin1String("''"), QLatin1String("'"));
    if (t.compare(QLatin1String("null"), Qt::CaseInsensitive) == 0)
        return {};
    const bool yes = t.compare(QLatin1String("true"), Qt::CaseInsensitive) == 0;
    if (yes || t.compare(QLatin1String("false"), Qt::CaseInsensitive) == 0)
        return yes;
    // No leading zeros: 007 is a code, not a number.
    static const QRegularExpression number(QStringLiteral("^-?(0|[1-9][0-9]*)(\\.[0-9]+)?$"));
    if (number.match(t).hasMatch()) {
        bool ok = false;
        if (const qlonglong integer = t.toLongLong(&ok); ok)
            return integer;
        if (t.contains(QLatin1Char('.')) && t.size() <= kExactDigits)
            return t.toDouble();
        return t;
    }
    return text;
}

// Whether `sql` can take its variables as driver parameters. Only the statements every engine
// accepts them in: PostgreSQL has none in DDL, SET and the like, SQLite none in a view.
bool takesParameters(const QString &sql, const QString &providerId)
{
    static const QRegularExpression first(
        QStringLiteral("^(?:\\s|\\(|--[^\\n]*\\n|#[^\\n]*\\n|/\\*.*?\\*/)*+([a-z]+)"),
        QRegularExpression::CaseInsensitiveOption | QRegularExpression::DotMatchesEverythingOption);
    static const QStringList commands { QStringLiteral("SELECT"),  QStringLiteral("INSERT"),
                                        QStringLiteral("UPDATE"),  QStringLiteral("DELETE"),
                                        QStringLiteral("WITH"),    QStringLiteral("VALUES"),
                                        QStringLiteral("REPLACE"), QStringLiteral("MERGE") };
    const QString command = first.match(sql).captured(1).toUpper();
    // EXEC takes no expression, so not the (-5) of a negative literal either.
    return commands.contains(command)
        || (isMssql(providerId)
            && (command == QLatin1String("EXEC") || command == QLatin1String("EXECUTE")));
}

} // namespace

// ---- running -----------------------------------------------------------------------------------

void QueryController::onRunRequested(const QVariantMap &request)
{
    bindConnections();
    const QString tabId = request.value(QStringLiteral("tabId")).toString();
    const int row = rowOf(tabId);
    ConnectionController *conns = connections();
    if (row < 0 || conns == nullptr)
        return;
    Tab &t = tabFor(tabId);

    const bool all = request.value(QStringLiteral("kind")).toString() == QLatin1String("all");
    Plan plan;
    plan.append = request.value(QStringLiteral("append")).toBool();
    plan.connectionId = request.value(QStringLiteral("connectionId")).toString();
    plan.text = m_tabs->textOf(row);
    const QVariantList ranges = request.value(QStringLiteral("ranges")).toList();
    plan.total
        = all ? static_cast<int>(ranges.size()) : request.value(QStringLiteral("count")).toInt();
    const int index = request.value(QStringLiteral("index")).toInt();
    int i = 0;
    for (const QVariant &v : ranges) {
        const QVariantMap r = v.toMap();
        Range range;
        range.begin = r.value(QStringLiteral("begin")).toInt();
        const qsizetype end = r.value(QStringLiteral("end")).toInt();
        range.sql = plan.text.mid(range.begin, end - range.begin);
        range.original = range.sql;
        range.startLine = r.value(QStringLiteral("startLine")).toInt();
        range.number = all ? i + 1 : index + 1;
        plan.ranges.push_back(std::move(range));
        ++i;
    }

    const auto profile = conns->model()->profile(QUuid::fromString(plan.connectionId));
    if (!profile) {
        t.plan = std::move(plan);
        t.next = 0;
        t.state->begin();
        failPlan(t, gone());
        return;
    }
    plan.production = profile->production;
    plan.connectionName = profile->name;
    plan.providerId = profile->providerId;

    t.unresolved.reset();
    QStringList names;
    for (const Range &r : std::as_const(plan.ranges))
        names += SqlVariables::names(r.sql, isMysql(plan.providerId));
    names.removeDuplicates();
    if (names.isEmpty()) {
        checkAndStart(t, std::move(plan));
        return;
    }
    QVariantList variables;
    for (const QString &name : std::as_const(names))
        variables.append(QVariantMap { { QStringLiteral("name"), name },
                                       { QStringLiteral("value"), t.variables.value(name) } });
    t.pending.reset();
    t.unresolved = std::move(plan);
    emit variablesRequested({ { QStringLiteral("tabId"), tabId },
                              { QStringLiteral("variables"), variables } });
}

void QueryController::provideVariables(const QString &tabId, const QVariantMap &values)
{
    Tab *t = find(tabId);
    if (t == nullptr || !t->unresolved)
        return;
    for (auto it = values.cbegin(); it != values.cend(); ++it)
        t->variables.insert(it.key(), it.value().toString());
    Plan plan = std::move(*t->unresolved);
    t->unresolved.reset();
    ConnectionController *conns = connections();
    IDatabaseProvider *provider = conns != nullptr ? conns->providerNow(plan.providerId) : nullptr;
    if (provider == nullptr) {
        announce(tabId, tr("The database engine could not be loaded."), true);
        return;
    }
    resolveVariables(plan, t->variables, provider->dialect());
    checkAndStart(*t, std::move(plan));
}

void QueryController::declineVariables(const QString &tabId)
{
    Tab *t = find(tabId);
    if (t == nullptr || !t->unresolved)
        return;
    t->unresolved.reset();
    announce(tabId, tr("Cancelled. Nothing was run."), false);
}

void QueryController::resolveVariables(Plan &plan, const QHash<QString, QString> &texts,
                                       const ISqlDialect &dialect)
{
    const bool mysql = isMysql(plan.providerId);
    for (Range &r : plan.ranges) {
        const QList<SqlVariableRef> refs = SqlVariables::find(r.original, mysql);
        if (refs.isEmpty())
            continue;
        QHash<QString, QVariant> values;
        bool parameters = takesParameters(r.original, plan.providerId);
        for (const SqlVariableRef &ref : refs) {
            QVariant value = variableValue(texts.value(ref.name));
            if (value.typeId() == QMetaType::Bool && isMssql(plan.providerId))
                value = value.toBool() ? 1 : 0; // T-SQL has no TRUE; a bit compares with 1 and 0
            // The MySQL provider writes a double with 17 digits, and 0.10000000000000001 is not
            // the 0.1 of a DECIMAL column.
            if (value.typeId() == QMetaType::Double && mysql)
                parameters = false;
            values.insert(ref.name, value);
        }
        ResolvedSql resolved
            = SqlVariables::resolve(r.original, values, dialect, parameters, mysql);
        r.sql = std::move(resolved.sql);
        r.parameters = std::move(resolved.parameters);
        for (const SqlVariableRef &ref : refs) {
            const qsizetype size = r.parameters.isEmpty()
                ? SqlVariables::resolve(QStringView(r.original).mid(ref.begin, ref.end - ref.begin),
                                        values, dialect, false, mysql)
                      .sql.size()
                : dialect.placeholder(static_cast<int>(r.markers.size()) + 1).size();
            r.markers.push_back({ ref.begin, ref.end, size });
        }
    }
}

void QueryController::checkAndStart(Tab &t, Plan plan)
{
    // One confirmation for the whole plan, before anything runs.
    QVariantList items;
    for (const Range &r : std::as_const(plan.ranges)) {
        const SqlRisk risk = SqlSafety::check(r.sql, plan.production);
        if (risk == SqlRisk::None)
            continue;
        items.append(QVariantMap {
            { QStringLiteral("label"),
              tr("Statement %1 of %2, line %3").arg(r.number).arg(plan.total).arg(r.startLine) },
            { QStringLiteral("risk"), riskText(risk) },
            { QStringLiteral("sql"), preview(r.sql) } });
    }
    if (items.isEmpty()) {
        t.pending.reset();
        start(t, std::move(plan));
        return;
    }
    const QString name = plan.connectionName;
    const bool production = plan.production;
    t.pending = std::move(plan);
    emit confirmationRequested({ { QStringLiteral("tabId"), t.id },
                                 { QStringLiteral("connectionName"), name },
                                 { QStringLiteral("production"), production },
                                 { QStringLiteral("items"), items } });
}

void QueryController::confirm(const QString &tabId)
{
    Tab *t = find(tabId);
    if (t == nullptr || !t->pending)
        return;
    Plan plan = std::move(*t->pending);
    t->pending.reset();
    start(*t, std::move(plan));
}

void QueryController::decline(const QString &tabId)
{
    Tab *t = find(tabId);
    if (t == nullptr || !t->pending)
        return;
    t->pending.reset();
    announce(tabId, tr("Cancelled. Nothing was run."), false);
}

void QueryController::start(Tab &t, Plan plan)
{
    // A plan that was running is replaced: Session::execute() cancels its statement, and the
    // terminal signal of that statement is skipped (see Tab::ops).
    dropPreflight(t);
    if (t.plan && t.plan->explain && !plan.explain)
        t.state->plan()->setCancelled(); // the plan that was being made is replaced
    t.connectionId = plan.connectionId;
    const QString database = m_tabs ? m_tabs->databaseOf(rowOf(t.id)) : QString();
    if (database != t.database) // sync() closes it when the choice changes; a new tab has none
        closeSession(t);
    t.database = database;
    t.plan = std::move(plan);
    t.next = 0;
    t.planId = ++m_nextPlan;
    t.cancelRequested = false;
    t.stage = Stage::None;
    t.columns.clear();
    t.elapsedBase = 0;
    t.elapsedTotal = 0;
    t.acceptRows = false; // rows of a fetch the new plan interrupted are dropped
    t.explainText.clear();
    t.explainRows = 0;
    t.explainCut = false;
    // A table that is read again keeps the rows on show until the first batch of the new read
    // arrives (the model swaps them in one reset); an Explain leaves the last result where it was.
    const bool rereading = t.plan->data && t.state->results()->columns() > 0;
    t.state->begin(t.plan->explain.has_value() || rereading,
                   t.plan->append && t.state->sets()->count() > 0);
    if (t.plan->data) {
        t.state->setCount(false, -1, {}); // the total of the previous view is stale
        if (rereading)
            t.state->results()->markStale();
    }
    if (const auto mode = t.plan->explain) {
        t.state->plan()->begin(*mode == ExplainMode::Analyze);
        emit planRequested(t.id);
    } else {
        emit runStarted(t.id);
    }
    if (t.session != nullptr)
        runNext(t);
    else
        openSession(t);
}

void QueryController::openSession(Tab &t)
{
    ConnectionController *conns = connections();
    if (conns == nullptr)
        return;
    const auto profile = conns->model()->profile(QUuid::fromString(t.connectionId));
    if (!profile) {
        failPlan(t, gone());
        return;
    }
    switch (profile->passwordMode) {
    case PasswordMode::None:
        proceed(t, {});
        break;
    case PasswordMode::Saved:
        t.stage = Stage::ReadingPassword;
        conns->readPassword(profile->id);
        break;
    case PasswordMode::AskEveryTime:
        if (const auto pw = conns->sessionPassword(profile->id)) {
            proceed(t, *pw);
            break;
        }
        t.stage = Stage::AwaitingPassword;
        emit passwordRequested(toId(profile->id), profile->name,
                               m_authFailed.contains(toId(profile->id)));
        break;
    }
}

void QueryController::proceed(Tab &t, const QString &password)
{
    t.stage = Stage::None;
    ConnectionController *conns = connections();
    if (conns == nullptr)
        return;
    const auto profile = conns->model()->profile(QUuid::fromString(t.connectionId));
    if (!profile) {
        failPlan(t, gone());
        return;
    }
    if (ConnectionPreflight::usesSsh(*profile)) {
        // The tunnel's secret and the server's host key first; onPreflightReady() goes on.
        t.stage = Stage::Preflight;
        t.preflight = conns->preflight()->begin(*profile, password);
        return;
    }
    openWith(t, *profile, Secrets { password });
}

void QueryController::openWith(Tab &t, const ConnectionProfile &profile, const Secrets &secrets)
{
    ConnectionController *conns = connections();
    if (conns == nullptr)
        return;
    // The plugin loads on a pool thread (once per engine); a cancel or a new plan in the meantime
    // changes the stage or the plan id, and the late answer is dropped.
    t.stage = Stage::LoadingPlugin;
    QVariantMap values = profile.values;
    if (!t.database.isEmpty())
        values.insert(QStringLiteral("database"), t.database);
    conns->core()->openSession(
        api::OpenConnection { profile.id, profile.providerId, values }, secrets, this,
        [this, tabId = t.id, planId = t.planId](const Result<api::SessionId> &created) {
            Tab *tab = find(tabId);
            if (tab == nullptr || tab->stage != Stage::LoadingPlugin || tab->planId != planId)
                return false;
            tab->stage = Stage::None;
            if (!created) {
                failPlan(*tab, created.error());
                return false;
            }
            attachSession(*tab, created.value());
            return true;
        });
}

void QueryController::attachSession(Tab &t, quarry::api::SessionId sessionId)
{
    ConnectionController *conns = connections();
    if (conns == nullptr)
        return;
    const QString id = t.id;
    // Owned by the core service, which has started opening it.
    Session *s = conns->core()->session(sessionId);
    t.session = s;
    t.opening = true;
    connect(s, &Session::opened, this, [this, id](const ServerInfo &info) { onOpened(id, info); });
    connect(s, &Session::columnsReady, this,
            [this, id](const std::vector<ColumnInfo> &columns) { onColumns(id, columns); });
    connect(s, &Session::finished, this,
            [this, id](const ExecutionStats &stats) { onFinished(id, stats); });
    connect(s, &Session::failed, this, [this, id](const Error &e) { onFailed(id, e); });
    connect(s, &Session::cancelled, this, [this, id] { onCancelled(id); });
    connect(s, &Session::batchReady, this,
            [this, id](const std::shared_ptr<const ResultBatch> &batch) { onBatch(id, batch); });
    connect(s, &Session::childrenReady, this,
            [this, id](quint64 request, const ObjectPath &, const std::vector<SchemaNode> &nodes) {
                onChildren(id, request, nodes);
            });
    connect(s, &Session::childrenFailed, this,
            [this, id](quint64 request, const ObjectPath &, const Error &e) {
                onChildrenFailed(id, request, e);
            });
    connect(s, &Session::changesApplied, this,
            [this, id](int count) { onChangesApplied(id, count); });
    connect(s, &Session::changesFailed, this,
            [this, id](int index, const Error &e) { onChangesFailed(id, index, e); });
    connect(s, &Session::transactionChanged, this, [this, id](bool active, int statements) {
        onTransactionChanged(id, active, statements);
    });
    connect(s, &Session::transactionFailed, this,
            [this, id](const Error &e) { onTransactionFailed(id, e); });
    emit sessionsChanged();
    runNext(t);
}

void QueryController::runNext(Tab &t)
{
    if (!t.plan || t.session == nullptr)
        return;
    if (t.next >= t.plan->ranges.size()) {
        finishDone(t);
        return;
    }
    if (t.plan->data && t.plan->ranges.at(t.next).sql.isEmpty()) {
        requestKey(t); // the select is written once the key of the table is known
        return;
    }
    if (t.plan->explain) {
        // The syntax can depend on the server (MySQL or MariaDB): onOpened() goes on from here.
        if (t.opening)
            return;
        if (t.plan->ranges.at(t.next).sql.isEmpty() && !prepareExplain(t))
            return;
    }
    const Range &r = t.plan->ranges.at(t.next);
    t.columns.clear();
    t.elapsedBase = t.elapsedTotal;
    // This statement replaces the stream of the previous one; the grid keeps its rows until a
    // statement with columns replaces them (the last one that returned columns wins).
    t.acceptRows = false;
    t.state->liveResults()->detachStream();
    if (t.plan->explain) {
        announce(t.id,
                 t.plan->explain == ExplainMode::Analyze ? tr("Running the query to analyze it")
                                                         : tr("Getting the query plan"),
                 false);
    } else {
        announce(t.id, tr("Running statement %1 of %2").arg(r.number).arg(t.plan->total), false);
    }
    t.ops.push_back(t.planId);
    Statement statement;
    statement.sql = r.sql;
    statement.parameters = r.parameters;
    statement.fetchSize = kFetchSize;
    if (t.plan->explain)
        statement.fetchSize = kExplainFetchRows;
    else if (t.plan->data)
        statement.fetchSize = m_dataPageRows;
    t.statementStart = QDateTime::currentDateTimeUtc();
    t.statementClock.start();
    // Manual mode: queued in order before the statement, so it runs inside the transaction.
    if (t.state->manualTransaction() && !t.plan->data && !t.txBeginSent) {
        t.txBeginSent = true;
        t.session->beginTransaction();
    }
    t.session->execute(statement);
}

bool QueryController::currentOp(const Tab &t) const
{
    return t.plan && !t.ops.isEmpty() && t.ops.first() == t.planId;
}

// Takes the finished execute off the list; true when it belongs to the plan that is running.
bool QueryController::popOp(Tab &t)
{
    if (t.ops.isEmpty())
        return false;
    const quint64 id = t.ops.takeFirst();
    return t.plan && id == t.planId;
}

void QueryController::onOpened(const QString &tabId, const ServerInfo &info)
{
    Tab *t = find(tabId);
    if (t == nullptr)
        return;
    const bool wasOpening = t->opening;
    t->opening = false;
    t->product = info.product;
    if (t->state->manualTransaction())
        t->state->setTransaction(true, t->state->transactionOpen(), t->state->pendingStatements(),
                                 transactionNoteFor(info.product));
    m_authFailed.remove(t->connectionId);
    if (ConnectionController *conns = connections())
        conns->preflight()->openSucceeded(QUuid::fromString(t->connectionId));
    // An Explain waited for the server's product to write its statement.
    if (wasOpening && t->plan && t->plan->explain && t->ops.isEmpty())
        runNext(*t);
}

void QueryController::onColumns(const QString &tabId, const std::vector<ColumnInfo> &columns)
{
    Tab *t = find(tabId);
    if (t == nullptr || !currentOp(*t))
        return;
    t->columns.clear();
    for (const ColumnInfo &c : columns)
        t->columns.append(c.name);
    if (t->plan && t->plan->explain) // the rows are the plan's text, not a grid
        return;
    if (!columns.empty()) {
        if (t->plan && t->next < t->plan->ranges.size()) {
            t->resultSql = t->plan->ranges.at(t->next).sql;
            t->resultParameters = t->plan->ranges.at(t->next).parameters;
        }
        t->acceptRows = true;
        if (t->plan && !t->plan->data && t->next < t->plan->ranges.size())
            t->state->addRows(t->plan->ranges.at(t->next).number, t->resultSql, t->resultParameters)
                ->begin(columns);
        else
            t->state->liveResults()->begin(columns);
    }
}

void QueryController::onBatch(const QString &tabId, const std::shared_ptr<const ResultBatch> &batch)
{
    Tab *t = find(tabId);
    if (t != nullptr && t->plan && t->plan->explain) {
        if (currentOp(*t))
            appendExplain(*t, *batch);
        return;
    }
    if (t != nullptr && t->acceptRows)
        t->state->liveResults()->append(batch);
}

// The grid asks for more rows of the last result. Only an idle session can: a plan that is
// running owns it (and its next statement replaces the stream anyway).
void QueryController::onFetchRequested(const QString &tabId, qsizetype rows)
{
    Tab *t = find(tabId);
    if (t == nullptr)
        return;
    if (t->session == nullptr || t->plan || t->applying || !t->ops.isEmpty() || !t->acceptRows) {
        t->state->liveResults()->fetchDeclined();
        return;
    }
    t->ops.push_back(kFetchOp);
    t->session->fetchMore(rows);
}

bool QueryController::popFetchOp(Tab &t)
{
    if (t.ops.isEmpty() || t.ops.first() != kFetchOp)
        return false;
    t.ops.removeFirst();
    return true;
}

// A plan that started meanwhile owns the state: what the interrupted fetch ended with is stale.
void QueryController::onFetchFinished(Tab &t, const ExecutionStats &stats)
{
    if (t.plan)
        return;
    t.elapsedTotal = t.elapsedBase + stats.elapsedMs;
    t.state->setSummary(stats.rowsFetched, stats.affectedRows.value_or(-1), t.elapsedTotal,
                        t.columns, stats.atEnd);
    t.state->liveResults()->finishStream(stats.atEnd);
}

void QueryController::onFetchFailed(Tab &t, const Error &error)
{
    if (t.plan)
        return;
    t.state->liveResults()->streamLost();
    t.state->messages()->append(
        { QStringLiteral("error"), kindText(error.kind), error.message, error.detail, 0, 0 });
    announce(t.id, error.message, true);
    emit planFailed(t.id);
}

void QueryController::onFinished(const QString &tabId, const ExecutionStats &stats)
{
    Tab *t = find(tabId);
    if (t == nullptr)
        return;
    if (popFetchOp(*t)) {
        onFetchFinished(*t, stats);
        return;
    }
    if (!popOp(*t) || !t->plan)
        return;
    if (t->plan->explain) {
        finishExplain(*t, stats);
        return;
    }
    t->elapsedTotal = t->elapsedBase + stats.elapsedMs;
    if (!t->columns.isEmpty())
        t->state->liveResults()->finishStream(stats.atEnd);
    t->state->setSummary(stats.rowsFetched, stats.affectedRows.value_or(-1), t->elapsedTotal,
                         t->columns, stats.atEnd);
    recordStatement(*t, true, stats.elapsedMs,
                    stats.affectedRows.value_or(t->columns.isEmpty() ? -1 : stats.rowsFetched), {});
    const Range &r = t->plan->ranges.at(t->next);
    if (SqlSafety::changesSchema(r.sql))
        emit schemaChanged(t->plan->connectionId);
    t->state->messages()->append({ QStringLiteral("statement"),
                                   tr("Statement"),
                                   tr("Statement %1 of %2: %3")
                                       .arg(r.number)
                                       .arg(t->plan->total)
                                       .arg(t->state->resultText()),
                                   {},
                                   0,
                                   0 });
    for (const QString &n : stats.notices)
        t->state->messages()->append({ QStringLiteral("notice"), tr("Notice"), n, {}, 0, 0 });
    if (!t->plan->data && t->columns.isEmpty()) {
        ResultSet set;
        set.kind = ResultSet::Kind::Message;
        set.number = r.number;
        set.text = tr("%1 · %2 ms").arg(t->state->resultText()).arg(stats.elapsedMs);
        set.detail = stats.notices.join(QLatin1Char('\n'));
        t->state->addNote(std::move(set));
    }
    if (t->cancelRequested) { // the statement ended before the cancel reached it
        finishCancelled(*t);
        return;
    }
    ++t->next;
    runNext(*t);
}

void QueryController::onFailed(const QString &tabId, const Error &error)
{
    Tab *t = find(tabId);
    if (t == nullptr)
        return;
    if (t->opening) { // open() failed; the statement queued behind it goes with the session
        ConnectionController *conns = connections();
        Error shown = error;
        bool sshAuth = false;
        if (conns != nullptr) {
            if (const auto profile = conns->model()->profile(QUuid::fromString(t->connectionId))) {
                sshAuth = ConnectionPreflight::isSshAuthError(*profile, error);
                shown = conns->preflight()->openFailed(*profile, error);
            }
        }
        if (error.kind == ErrorKind::Authentication && conns != nullptr && !sshAuth) {
            m_authFailed.insert(t->connectionId);
            // A wrong password must not be tried again silently.
            conns->forgetPassword(QUuid::fromString(t->connectionId));
        }
        closeSession(*t);
        if (t->plan)
            failPlan(*t, shown);
        return;
    }
    if (error.kind == ErrorKind::Connection) {
        onSessionLost(*t, error);
        return;
    }
    if (popFetchOp(*t)) {
        onFetchFailed(*t, error);
        return;
    }
    if (popOp(*t)) {
        if (error.kind != ErrorKind::Cancelled)
            recordStatement(*t, false, t->statementClock.elapsed(), -1, error.message);
        failPlan(*t, error);
    }
}

bool QueryController::retryRead(Tab &t)
{
    if (!t.plan || !t.plan->data || t.plan->retried || t.applying || t.state->transactionOpen())
        return false;
    t.plan->retried = true;
    closeSession(t);
    emit sessionsChanged();
    openSession(t);
    return true;
}

void QueryController::onSessionLost(Tab &t, const Error &error)
{
    const bool transaction = t.state->transactionOpen();
    const bool fetching = popFetchOp(t);
    const bool running = !fetching && popOp(t);
    if (!fetching && retryRead(t))
        return;
    closeSession(t);
    emit sessionsChanged();
    if (fetching) {
        onFetchFailed(t, error);
    } else if (running) {
        recordStatement(t, false, t.statementClock.elapsed(), -1, error.message);
        failPlan(t, error);
    } else if (t.plan) {
        openSession(t); // the dead statement was of a replaced plan: the current one still runs
        return;
    }
    if (transaction) {
        const QString text = tr("The open transaction was lost with the connection.");
        t.state->messages()->append(
            { QStringLiteral("error"), kindText(error.kind), text, {}, 0, 0 });
        announce(t.id, text, true);
    }
    t.state->setConnectionLost(true);
}

void QueryController::onCancelled(const QString &tabId)
{
    Tab *t = find(tabId);
    if (t == nullptr)
        return;
    if (t->opening) {
        closeSession(*t);
        if (t->plan)
            finishCancelled(*t);
        return;
    }
    if (popFetchOp(*t)) {
        if (!t->plan)
            t->state->liveResults()->streamLost();
        return;
    }
    if (popOp(*t))
        finishCancelled(*t);
}

void QueryController::cancel(const QString &tabId)
{
    Tab *t = find(tabId);
    if (t == nullptr || !t->plan)
        return;
    t->cancelRequested = true;
    // Waiting for a password, the keychain or the SSH tunnel's checks, or nothing sent yet:
    // nothing to interrupt.
    if (t->stage != Stage::None || t->session == nullptr || t->ops.isEmpty()) {
        dropPreflight(*t);
        t->stage = Stage::None;
        finishCancelled(*t);
        return;
    }
    t->session->cancel();
}

void QueryController::cancelCurrent()
{
    if (m_tabs)
        cancel(m_tabs->idOf(m_tabs->currentIndex()));
}

void QueryController::finishDone(Tab &t)
{
    const QueryState &s = *t.state;
    QString text;
    if (!s.columns().isEmpty())
        text = tr("Done: %1 in %2 ms").arg(s.resultText()).arg(s.elapsedMs());
    else if (s.affectedRows() >= 0)
        text = s.resultText();
    else
        text = tr("Done in %1 ms").arg(s.elapsedMs());
    if (t.plan && !t.plan->data && !t.plan->explain)
        t.state->selectFinal();
    t.plan.reset();
    t.afterSave = false; // the new rows replaced the pending changes
    t.state->results()->abandonStale();
    t.state->finish(QueryState::State::Done);
    announce(t.id, text, false);
}

void QueryController::finishCancelled(Tab &t)
{
    if (t.plan && t.plan->explain)
        t.state->plan()->setCancelled();
    // The statement that was cancelled before it had rows gets its own tab.
    if (t.plan && !t.plan->data && !t.plan->explain && t.next < t.plan->ranges.size()) {
        const int number = t.plan->ranges.at(t.next).number;
        const int last = t.state->sets()->count() - 1;
        if (last < 0 || t.state->sets()->at(last)->number != number + t.state->numberBase()) {
            ResultSet set;
            set.kind = ResultSet::Kind::Cancelled;
            set.number = number;
            set.text = tr("Query cancelled");
            t.state->addNote(std::move(set));
        }
    }
    t.plan.reset();
    t.cancelRequested = false;
    endReload(t); // a cancelled reload leaves the old rows where they were
    t.state->messages()->append(
        { QStringLiteral("cancelled"), tr("Cancelled"), tr("Query cancelled"), {}, 0, 0 });
    t.state->finish(QueryState::State::Cancelled);
    announce(t.id, tr("Query cancelled"), false);
}

void QueryController::failPlan(Tab &t, const Error &error)
{
    int offset = -1;
    int length = 0;
    int line = 0;
    int column = 0;
    const int row = rowOf(t.id);
    const int position = error.position.value_or(-1);
    const bool explaining = t.plan && t.plan->explain;
    // The position only means something for the text that was run (not for an EXPLAIN of it).
    if (t.plan && !explaining && position >= 0 && t.next < t.plan->ranges.size() && row >= 0
        && !t.plan->text.isEmpty() && m_tabs->textOf(row) == t.plan->text) {
        const QString &text = t.plan->text;
        const Range &r = t.plan->ranges.at(t.next);
        const qsizetype size = text.size();
        // Back from the text that was sent to the user's: a value is not as long as its variable.
        qsizetype at = std::min<qsizetype>(position, r.sql.size());
        qsizetype grown = 0; // what the variables before `at` add to its position
        qsizetype variable = 0; // `at` is inside a value: the length of its variable
        for (const Marker &m : r.markers) {
            if (at + grown < m.begin)
                break;
            if (at + grown < m.begin + m.size) {
                at = m.begin - grown;
                variable = m.end - m.begin;
                break;
            }
            grown += m.end - m.begin - m.size;
        }
        at += grown;
        // At the very end (e.g. "unexpected end of input") the last character is underlined.
        offset = static_cast<int>(std::min(r.begin + at, size - 1));
        qsizetype end = offset;
        while (end < size && isWordChar(text.at(end)))
            ++end;
        length = std::max({ 1, static_cast<int>(end) - offset, static_cast<int>(variable) });
        line = 1 + static_cast<int>(QStringView(text).left(offset).count(QLatin1Char('\n')));
        const qsizetype lastBreak
            = offset > 0 ? text.lastIndexOf(QLatin1Char('\n'), offset - 1) : -1;
        column = static_cast<int>(offset - lastBreak);
    }
    if (t.plan && !t.plan->data && !explaining && t.next < t.plan->ranges.size()) {
        ResultSet set;
        set.kind = ResultSet::Kind::Error;
        set.number = t.plan->ranges.at(t.next).number;
        set.title = kindText(error.kind);
        set.text = error.message;
        set.detail = error.detail;
        set.line = line;
        set.column = column;
        t.state->addNote(std::move(set));
    }
    // A data tab that failed to read its rows with a typed condition: the filter box says it.
    const bool badView = t.plan && t.plan->data && !t.whereExpression.isEmpty();
    t.plan.reset();
    t.cancelRequested = false;
    endReload(t); // a failed reload leaves the old rows where they were
    t.state->messages()->append({ QStringLiteral("error"), kindText(error.kind), error.message,
                                  error.detail, line, column });
    t.state->setError(offset, length, line, column);
    if (t.table)
        t.state->edits()->setLastError(error.message);
    t.state->finish(QueryState::State::Failed);
    QString text = error.message;
    if (line > 0)
        text += QLatin1Char(' ') + tr("Error at line %1, column %2").arg(line).arg(column);
    announce(t.id, text, true);
    if (badView)
        emit viewFailed(t.id,
                        error.detail.isEmpty() ? error.message
                                               : error.message + QLatin1Char(' ') + error.detail);
    if (explaining) // the Plan tab says it; the results stay in front
        t.state->plan()->setFailure(error.message, error.detail, {});
    else
        emit planFailed(t.id);
}

void QueryController::onPasswordAvailable(QUuid id, const QString &password)
{
    const QString key = toId(id);
    for (const QString &tabId : tabIds()) {
        Tab *t = find(tabId);
        if (t != nullptr && t->plan && t->stage == Stage::ReadingPassword && t->connectionId == key)
            proceed(*t, password);
    }
}

void QueryController::onPasswordUnavailable(QUuid id, const Error &error)
{
    const QString key = toId(id);
    for (const QString &tabId : tabIds()) {
        Tab *t = find(tabId);
        if (t != nullptr && t->plan && t->stage == Stage::ReadingPassword
            && t->connectionId == key) {
            t->stage = Stage::None;
            failPlan(*t, error);
        }
    }
}

QueryController::Tab *QueryController::findByPreflight(int request)
{
    for (const QString &tabId : tabIds()) {
        Tab *t = find(tabId);
        if (t != nullptr && t->plan && t->stage == Stage::Preflight && t->preflight == request)
            return t;
    }
    return nullptr;
}

void QueryController::onPreflightReady(int request, const Secrets &secrets)
{
    Tab *t = findByPreflight(request);
    ConnectionController *conns = connections();
    if (t == nullptr || conns == nullptr)
        return;
    t->preflight = 0;
    t->stage = Stage::None;
    const auto profile = conns->model()->profile(QUuid::fromString(t->connectionId));
    if (!profile) {
        failPlan(*t, gone());
        return;
    }
    openWith(*t, *profile, secrets);
}

void QueryController::onPreflightFailed(int request, const Error &error)
{
    Tab *t = findByPreflight(request);
    if (t == nullptr)
        return;
    t->preflight = 0;
    t->stage = Stage::None;
    failPlan(*t, error);
}

// The user dismissed the SSH secret or the host key prompt.
void QueryController::onPreflightCancelled(int request)
{
    Tab *t = findByPreflight(request);
    if (t == nullptr)
        return;
    t->preflight = 0;
    t->stage = Stage::None;
    finishCancelled(*t);
}

void QueryController::providePassword(const QString &connectionId, const QString &password)
{
    ConnectionController *conns = connections();
    if (conns == nullptr)
        return;
    conns->rememberPassword(QUuid::fromString(connectionId), password);
    for (const QString &tabId : tabIds()) {
        Tab *t = find(tabId);
        if (t != nullptr && t->plan && t->stage == Stage::AwaitingPassword
            && t->connectionId == connectionId)
            proceed(*t, password);
    }
}

void QueryController::cancelPassword(const QString &connectionId)
{
    for (const QString &tabId : tabIds()) {
        Tab *t = find(tabId);
        if (t != nullptr && t->plan && t->stage == Stage::AwaitingPassword
            && t->connectionId == connectionId) {
            t->stage = Stage::None;
            finishCancelled(*t);
        }
    }
}

} // namespace quarry::ui
