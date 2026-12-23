#include "query_state.h"

#include <algorithm>

namespace quarry::ui {

namespace {

constexpr int kTickMs = 1000;

} // namespace

QueryState::QueryState(QObject *parent)
    : QObject(parent)
    , m_messages(this)
    , m_results(this)
    , m_none(this)
    , m_sets(this)
    , m_edits(&m_results, this)
    , m_plan(this)
{
    connect(&m_results, &ResultTableModel::fetchRequested, this, &QueryState::fetchRequested);
    m_tick.setInterval(kTickMs);
    connect(&m_tick, &QTimer::timeout, this, &QueryState::changed);
    // Here and not in the UI: a run that ends in a background tab opens that tab's panel too.
    connect(&m_messages, &QueryMessagesModel::appended, this, [this](const QString &kind) {
        if (!m_edits.active() || kind == QLatin1String("error") || kind == QLatin1String("notice"))
            setPanelOpen(true);
    });
}

void QueryState::setPanelOpen(bool open)
{
    if (open == m_panelOpen)
        return;
    m_panelOpen = open;
    emit panelOpenChanged();
}

void QueryState::setPane(const QString &pane)
{
    if (pane == m_pane)
        return;
    m_pane = pane;
    emit paneChanged();
}

ResultTableModel *QueryState::results()
{
    const ResultSet *set = currentSet();
    if (set == nullptr)
        return &m_results;
    return set->model != nullptr ? set->model : &m_none;
}

void QueryState::setCurrentResult(int row)
{
    if (row == m_currentResult || m_sets.at(row) == nullptr)
        return;
    m_currentResult = row;
    emit currentResultChanged();
}

QString QueryState::currentKind() const
{
    const ResultSet *set = currentSet();
    return set == nullptr || set->kind == ResultSet::Kind::Rows
        ? QString()
        : ResultSetsModel::kindName(set->kind);
}

QString QueryState::currentTitle() const
{
    return currentSet() ? currentSet()->title : QString();
}

QString QueryState::currentText() const
{
    return currentSet() ? currentSet()->text : QString();
}

QString QueryState::currentDetail() const
{
    return currentSet() ? currentSet()->detail : QString();
}

int QueryState::currentLine() const
{
    return currentSet() ? currentSet()->line : 0;
}

int QueryState::currentColumn() const
{
    return currentSet() ? currentSet()->column : 0;
}

ResultTableModel *QueryState::addRows(int number, const QString &sql,
                                      const QVariantList &parameters)
{
    ResultTableModel *model = &m_results;
    if (m_resultsTaken) {
        model = new ResultTableModel(this);
        connect(model, &ResultTableModel::fetchRequested, this, &QueryState::fetchRequested);
        m_extra.push_back(model);
    }
    m_resultsTaken = true;
    m_live = model;
    ResultSet set;
    set.number = number;
    set.model = model;
    set.sql = sql;
    set.parameters = parameters;
    addNote(std::move(set));
    return model;
}

void QueryState::addNote(ResultSet set)
{
    set.number += m_numberBase;
    m_currentResult = m_sets.append(std::move(set));
    emit currentResultChanged();
}

void QueryState::selectFinal()
{
    for (int row = m_sets.count() - 1; row >= 0; --row) {
        if (m_sets.at(row)->kind == ResultSet::Kind::Rows) {
            setCurrentResult(row);
            return;
        }
    }
    setCurrentResult(m_sets.count() - 1);
}

void QueryState::closeResult(int row)
{
    const ResultSet *set = m_sets.at(row);
    if (set == nullptr)
        return;
    ResultTableModel *model = set->model;
    const int current = m_currentResult;
    // The rows are given back at once, unless a statement is still reading into them.
    const bool release = model != nullptr && !(running() && model == m_live);
    // The last one: the empty Results tab must not take its place.
    if (m_sets.count() == 1 && !m_emptyClosed) {
        m_emptyClosed = true;
        emit closedChanged();
    }
    m_sets.remove(row);
    m_currentResult = m_sets.count() == 0
        ? -1
        : std::min(current > row ? current - 1 : current, m_sets.count() - 1);
    emit currentResultChanged();
    if (release)
        model->clear();
}

void QueryState::closeMessages()
{
    m_messagesClosed = true;
    emit closedChanged();
}

void QueryState::closePlan()
{
    m_planClosed = true;
    emit closedChanged();
}

void QueryState::closeEmpty()
{
    m_emptyClosed = true;
    emit closedChanged();
}

void QueryState::reopenTabs()
{
    if (!m_messagesClosed && !m_planClosed && !m_emptyClosed)
        return;
    m_messagesClosed = m_planClosed = m_emptyClosed = false;
    emit closedChanged();
}

void QueryState::clearSets()
{
    m_sets.clear();
    m_currentResult = -1;
    m_resultsTaken = false;
    m_live = &m_results;
    emit currentResultChanged(); // the view lets go of the extra models first
    for (ResultTableModel *model : std::as_const(m_extra))
        model->deleteLater();
    m_extra.clear();
}

QString QueryState::state() const
{
    switch (m_state) {
    case State::Idle:
        return QStringLiteral("idle");
    case State::Running:
        return QStringLiteral("running");
    case State::Done:
        return QStringLiteral("done");
    case State::Cancelled:
        return QStringLiteral("cancelled");
    case State::Failed:
        return QStringLiteral("failed");
    }
    return {};
}

int QueryState::elapsedSeconds() const
{
    return m_clock.isValid() ? static_cast<int>(m_clock.elapsed() / 1000) : 0;
}

QString QueryState::elapsedText() const
{
    const int s = elapsedSeconds();
    return QStringLiteral("%1:%2")
        .arg(s / 60, 2, 10, QLatin1Char('0'))
        .arg(s % 60, 2, 10, QLatin1Char('0'));
}

QString QueryState::resultText() const
{
    if (!m_columns.isEmpty()) {
        if (!m_atEnd)
            return tr("%1+ rows").arg(m_rows);
        return m_rows == 1 ? tr("1 row") : tr("%1 rows").arg(m_rows);
    }
    if (m_affected >= 0)
        return m_affected == 1 ? tr("1 row affected") : tr("%1 rows affected").arg(m_affected);
    return tr("Done");
}

QString QueryState::statusText() const
{
    switch (m_state) {
    case State::Idle:
        return {};
    case State::Running:
        return tr("Running… %1").arg(elapsedText());
    case State::Done:
        return tr("%1 · %2 ms").arg(resultText()).arg(m_elapsedMs);
    case State::Cancelled:
        return tr("Query cancelled");
    case State::Failed:
        return tr("Query failed");
    }
    return {};
}

void QueryState::begin(bool keepResults, bool append)
{
    setConnectionLost(false);
    if (!append)
        m_messages.clear();
    reopenTabs();
    m_numberBase = 0;
    if (append) {
        setPane(QStringLiteral("results"));
        for (int row = 0; row < m_sets.count(); ++row)
            m_numberBase = std::max(m_numberBase, m_sets.at(row)->number);
    } else if (!keepResults) {
        setPane(QStringLiteral("results")); // a normal run: the results come to the front
        clearSets();
        m_edits.unconfigure();
        m_results.clear();
    }
    m_hasSummary = false;
    m_rows = 0;
    m_affected = -1;
    m_elapsedMs = 0;
    m_columns.clear();
    m_atEnd = true;
    m_state = State::Running;
    m_clock.start();
    m_tick.start();
    setError(-1, 0, 0, 0);
    if (!keepResults)
        setCount(false, -1, {});
    emit changed();
}

void QueryState::setCount(bool counting, qint64 total, const QString &error)
{
    if (counting == m_counting && total == m_countedTotal && error == m_countError)
        return;
    m_counting = counting;
    m_countedTotal = total;
    m_countError = error;
    emit countChanged();
}

QString QueryState::transactionText() const
{
    if (!m_manual)
        return {};
    if (m_txStatements == 1)
        return tr("1 statement pending");
    return tr("%1 statements pending").arg(m_txStatements);
}

void QueryState::setTransaction(bool manual, bool open, int statements, const QString &note)
{
    if (manual == m_manual && open == m_txOpen && statements == m_txStatements && note == m_txNote)
        return;
    m_manual = manual;
    m_txOpen = open;
    m_txStatements = statements;
    m_txNote = note;
    emit transactionChanged();
}

void QueryState::setFilterOrigin(const QString &text)
{
    if (text == m_filterOrigin)
        return;
    m_filterOrigin = text;
    emit filterOriginChanged();
}

void QueryState::setSummary(qint64 rows, qint64 affected, qint64 elapsedMs,
                            const QStringList &columns, bool atEnd)
{
    m_hasSummary = true;
    m_rows = rows;
    m_affected = affected;
    m_elapsedMs = elapsedMs;
    m_columns = columns;
    m_atEnd = atEnd;
    emit changed();
}

void QueryState::finish(State state)
{
    m_tick.stop();
    m_state = state;
    emit changed();
}

void QueryState::reset()
{
    setConnectionLost(false);
    m_tick.stop();
    m_messages.clear();
    reopenTabs();
    clearSets();
    m_edits.unconfigure();
    m_results.clear();
    m_hasSummary = false;
    m_columns.clear();
    m_plan.clear();
    m_state = State::Idle;
    setError(-1, 0, 0, 0);
    setCount(false, -1, {});
    emit changed();
}

void QueryState::setError(int offset, int length, int line, int column)
{
    if (offset == m_errorOffset && length == m_errorLength && line == m_errorLine
        && column == m_errorColumn)
        return;
    m_errorOffset = offset;
    m_errorLength = length;
    m_errorLine = line;
    m_errorColumn = column;
    emit errorChanged();
}

void QueryState::clearError()
{
    setError(-1, 0, 0, 0);
}

} // namespace quarry::ui
