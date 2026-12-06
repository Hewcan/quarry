// Query plan (EXPLAIN) of the QueryController: support check, running it, the text it returns and
// its parse. Split from query_controller.cpp.
#include "connection_controller.h"
#include "editor_tabs_model.h"
#include "query_controller.h"
#include "query_controller_text.h"
#include "query_messages_model.h"

#include <quarry/cell_formatter.h>

#include <QTimer>

#include <algorithm>
#include <memory>

namespace quarry::ui {

namespace {

// A plan text up to this many characters is parsed on the UI thread (a few ms); a bigger one on
// the parse thread. ~256 KiB of JSON is a few thousand nodes, where the parser starts to be felt.
constexpr qsizetype kParseOnUiChars = qsizetype { 256 } * 1024;
// Beyond this the text is not kept: the plan could not be shown anyway (kMaxExplainNodes).
constexpr qsizetype kMaxExplainChars = qsizetype { 32 } * 1024 * 1024;

// Whether EXPLAIN ANALYZE of this statement changes nothing: it starts with SELECT or WITH and has
// no INSERT, UPDATE, DELETE or MERGE (a data-changing CTE) and no INTO (SELECT INTO makes
// a table) outside comments, strings and quoted names. What the scan is unsure of (an unterminated
// string) is "no". shortcut: SqlSafety has no such check; a function with side effects
// (SELECT nextval(...)) still counts as a read, which the confirmation before ANALYZE covers.
bool isReadOnlyQuery(QStringView sql)
{
    const qsizetype n = sql.size();
    QString first;
    qsizetype i = 0;
    while (i < n) {
        const QChar c = sql.at(i);
        if (c == QLatin1Char('-') && i + 1 < n && sql.at(i + 1) == QLatin1Char('-')) {
            const qsizetype end = sql.indexOf(QLatin1Char('\n'), i);
            i = end < 0 ? n : end + 1;
        } else if (c == QLatin1Char('/') && i + 1 < n && sql.at(i + 1) == QLatin1Char('*')) {
            const qsizetype end = sql.indexOf(QStringView(u"*/"), i + 2);
            if (end < 0)
                return false;
            i = end + 2;
        } else if (c == QLatin1Char('\'') || c == QLatin1Char('"') || c == QLatin1Char('`')) {
            qsizetype j = i + 1;
            while (true) {
                const qsizetype end = sql.indexOf(c, j);
                if (end < 0)
                    return false;
                if (end + 1 < n && sql.at(end + 1) == c) { // doubled quote
                    j = end + 2;
                    continue;
                }
                i = end + 1;
                break;
            }
        } else if (c == QLatin1Char('$')) { // $tag$ ... $tag$
            qsizetype j = i + 1;
            while (j < n && isWordChar(sql.at(j)))
                ++j;
            if (j < n && sql.at(j) == QLatin1Char('$')) {
                const QStringView tag = sql.mid(i, j - i + 1);
                const qsizetype end = sql.indexOf(tag, j + 1);
                if (end < 0)
                    return false;
                i = end + tag.size();
            } else {
                i = i + 1;
            }
        } else if (isWordChar(c)) {
            qsizetype j = i;
            while (j < n && isWordChar(sql.at(j)))
                ++j;
            if (c.isLetter() || c == QLatin1Char('_')) {
                const QString word = sql.mid(i, j - i).toString().toUpper();
                if (first.isEmpty())
                    first = word;
                static const QStringList writes { QStringLiteral("INSERT"),
                                                  QStringLiteral("UPDATE"),
                                                  QStringLiteral("DELETE"), QStringLiteral("MERGE"),
                                                  QStringLiteral("INTO") };
                if (writes.contains(word))
                    return false;
            }
            i = j;
        } else {
            ++i;
        }
    }
    return first == QLatin1String("SELECT") || first == QLatin1String("WITH");
}

} // namespace

// ---- query plan --------------------------------------------------------------------------------

bool QueryController::supportsExplain(const QString &connectionId)
{
    ConnectionController *conns = connections();
    if (conns == nullptr || connectionId.isEmpty())
        return false;
    const auto profile = conns->model()->profile(QUuid::fromString(connectionId));
    if (!profile)
        return false;
    // Not loaded yet: false now, and the load that starts in the background ends in
    // providerLoaded().
    IDatabaseProvider *provider = conns->providerNow(profile->providerId);
    return provider != nullptr && provider->info().caps.testFlag(Capability::Explain);
}

void QueryController::refuseExplain(const QString &tabId, const QString &message)
{
    tabFor(tabId).state->plan()->setNotice(message);
    emit planRequested(tabId);
}

QVariantMap QueryController::explain(const QString &tabId, bool analyze, int position)
{
    bindConnections();
    QVariantMap out { { QStringLiteral("ok"), false },
                      { QStringLiteral("message"), QString() },
                      { QStringLiteral("ranges"), QVariantList() } };
    const auto say = [&out](const QString &message) {
        out.insert(QStringLiteral("message"), message);
        return out;
    };
    const int row = rowOf(tabId);
    ConnectionController *conns = connections();
    if (row < 0 || conns == nullptr)
        return say(tr("No query is open."));
    if (m_tabs->isData(row))
        return say(tr("A data tab shows a table; it has no query to explain."));
    if (m_tabs->isMigration(row))
        return say(tr("A migration tab shows code; it has no query to explain."));
    const QString connectionId = m_tabs->connectionIdOf(row);
    if (connectionId.isEmpty())
        return say(tr("Choose a connection first."));
    const auto profile = conns->model()->profile(QUuid::fromString(connectionId));
    if (!profile)
        return say(gone().message);
    IDatabaseProvider *provider = conns->providerNow(profile->providerId);
    if (provider == nullptr)
        return say(tr("The database engine is not ready yet. Try again in a moment."));
    const ProviderInfo info = provider->info();

    // The statement under the cursor, split from the text as it is now (like Run).
    const QVariantMap found = m_tabs->statementNow(row, position);
    if (found.value(QStringLiteral("index")).toInt() < 0)
        return say(tr("Nothing to run."));
    const QString text = m_tabs->textOf(row);
    const int begin = found.value(QStringLiteral("begin")).toInt();
    const int end = found.value(QStringLiteral("end")).toInt();
    const QString sql = text.mid(begin, end - begin).trimmed();
    if (sql.isEmpty())
        return say(tr("Nothing to run."));

    Tab &t = tabFor(tabId);
    const ExplainMode mode = analyze ? ExplainMode::Analyze : ExplainMode::Plan;
    // Every statement of one tab goes through one conversation: refused ones say why in the Plan
    // tab and in words for the screen reader, and start nothing.
    const auto refuse = [&](const QString &message) {
        refuseExplain(tabId, message);
        return say(message);
    };
    if (!info.caps.testFlag(Capability::Explain))
        return refuse(tr("%1 can't show a query plan.").arg(info.displayName));
    if (provider->dialect().explainStatement(sql, mode, t.product).isEmpty()) {
        return refuse(analyze
                          ? tr("%1 can't run Explain analyze. Use Explain to see the estimated "
                               "plan.")
                                .arg(info.displayName)
                          : tr("%1 can't show a plan for this statement.").arg(info.displayName));
    }
    if (analyze && !isReadOnlyQuery(sql)) {
        return refuse(tr("Explain analyze runs the statement, so it only takes SELECT queries. Use "
                         "Explain to see the plan without running it."));
    }

    Plan plan;
    plan.connectionId = connectionId;
    plan.connectionName = profile->name;
    plan.production = profile->production;
    plan.text = text;
    plan.total = 1;
    plan.explain = mode;
    plan.explainSql = sql;
    Range range;
    range.begin = begin;
    range.startLine = found.value(QStringLiteral("startLine")).toInt();
    plan.ranges.push_back(std::move(range));

    out.insert(QStringLiteral("ok"), true);
    out.insert(QStringLiteral("ranges"), QVariantList { found });
    out.insert(QStringLiteral("message"),
               analyze ? tr("Explain analyze, line %1").arg(plan.ranges.front().startLine)
                       : tr("Explain, line %1").arg(plan.ranges.front().startLine));
    if (!analyze) {
        t.pending.reset();
        start(t, std::move(plan));
        return out;
    }
    // The whole query runs: nothing starts until the user agrees.
    t.pending = std::move(plan);
    emit analyzeConfirmationRequested({ { QStringLiteral("tabId"), tabId },
                                        { QStringLiteral("connectionName"), profile->name },
                                        { QStringLiteral("production"), profile->production },
                                        { QStringLiteral("sql"), preview(sql) } });
    return out;
}

// The EXPLAIN of the user's statement, as this engine and server write it. false: nothing to send.
bool QueryController::prepareExplain(Tab &t)
{
    if (!t.plan)
        return false;
    const ISqlDialect *dialect = dialectOf(t);
    const ExplainMode mode = t.plan->explain.value_or(ExplainMode::Plan);
    const QString sql
        = dialect ? dialect->explainStatement(t.plan->explainSql, mode, t.product) : QString();
    if (sql.isEmpty()) {
        failPlan(t,
                 Error { ErrorKind::Unsupported,
                         tr("This engine can't show a plan for this statement."),
                         {},
                         {},
                         {} });
        return false;
    }
    t.plan->ranges[t.next].sql = sql;
    return true;
}

// The cells of a row joined by a tab and the rows by a newline: what parseExplain() reads. No
// QVariant per cell: the text comes straight from the column buffers.
void QueryController::appendExplain(Tab &t, const ResultBatch &batch)
{
    for (qsizetype r = 0; r < batch.rowCount && !t.explainCut; ++r) {
        if (t.explainRows++ > 0)
            t.explainText += QLatin1Char('\n');
        bool firstCell = true;
        for (const ColumnBuffer &column : batch.columns) {
            if (!firstCell)
                t.explainText += QLatin1Char('\t');
            firstCell = false;
            if (!column.isNull(r))
                t.explainText += CellFormatter::copy(column, r);
        }
        t.explainCut = t.explainText.size() > kMaxExplainChars;
    }
}

void QueryController::explainFailed(Tab &t, const Error &error, const QString &rawText)
{
    t.plan.reset();
    t.cancelRequested = false;
    t.state->messages()->append(
        { QStringLiteral("error"), kindText(error.kind), error.message, error.detail, 0, 0 });
    t.state->plan()->setFailure(error.message, error.detail, rawText);
    t.state->finish(QueryState::State::Failed);
    announce(t.id, error.message, true);
}

// The EXPLAIN ran: its rows are in explainText. A small text is parsed here; a big one on the
// parse thread, so the UI never waits for it, and its result comes back as a queued call.
void QueryController::finishExplain(Tab &t, const ExecutionStats &stats)
{
    if (!t.plan)
        return;
    t.elapsedTotal = t.elapsedBase + stats.elapsedMs;
    recordStatement(t, true, stats.elapsedMs, stats.rowsFetched, {});
    if (t.cancelRequested) { // the statement ended before the cancel reached it
        t.explainText.clear();
        finishCancelled(t);
        return;
    }
    QString text = std::move(t.explainText);
    t.explainText.clear();
    const ISqlDialect *dialect = dialectOf(t);
    if (t.explainCut) {
        explainFailed(
            t, Error { ErrorKind::Internal, tr("The plan is too large to show."), {}, {}, {} }, {});
        return;
    }
    if (dialect == nullptr) {
        explainFailed(
            t,
            Error {
                ErrorKind::Internal, tr("The database engine could not be loaded."), {}, {}, {} },
            text);
        return;
    }
    const ExplainMode mode = t.plan->explain.value_or(ExplainMode::Plan);
    if (text.size() <= kParseOnUiChars) {
        onExplainParsed(t.id, t.planId, dialect->parseExplain(text, mode, t.product), text);
        return;
    }
    const auto input = std::make_shared<const QString>(std::move(text));
    m_parsePool.start([this, dialect, input, mode, product = t.product, id = t.id,
                       planId = t.planId] {
        auto parsed
            = std::make_shared<Result<ExplainPlan>>(dialect->parseExplain(*input, mode, product));
        QMetaObject::invokeMethod(
            this,
            [this, id, planId, parsed, input] {
                onExplainParsed(id, planId, std::move(*parsed), *input);
            },
            Qt::QueuedConnection);
    });
}

void QueryController::onExplainParsed(const QString &tabId, quint64 planId,
                                      Result<ExplainPlan> &&parsed, const QString &text)
{
    Tab *t = find(tabId);
    // A plan that was cancelled or replaced meanwhile left nothing to receive this.
    if (t == nullptr || !t->plan || !t->plan->explain || t->planId != planId)
        return;
    if (!parsed) {
        explainFailed(*t, parsed.error(), text);
        return;
    }
    ExplainPlan plan = std::move(parsed).value();
    if (plan.rawText.isEmpty())
        plan.rawText = text;
    PlanModel *model = t->state->plan();
    model->setPlan(plan);
    const int steps = model->nodeCount();
    t->state->setSummary(0, -1, t->elapsedTotal, {}, true);
    t->plan.reset();
    t->state->finish(QueryState::State::Done);
    QString said
        = steps == 1 ? tr("Query plan ready, 1 step") : tr("Query plan ready, %1 steps").arg(steps);
    if (model->truncated())
        said += QLatin1String(". ") + tr("Showing the first %1 steps").arg(steps);
    t->state->messages()->append({ QStringLiteral("statement"), tr("Statement"), said, {}, 0, 0 });
    announce(tabId, said, false);
}

} // namespace quarry::ui
