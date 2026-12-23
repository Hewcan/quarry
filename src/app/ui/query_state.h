#pragma once

#include "plan_model.h"
#include "query_messages_model.h"
#include "result_sets_model.h"
#include "result_table_model.h"
#include "table_edit_model.h"

#include <QElapsedTimer>
#include <QObject>
#include <QStringList>
#include <QTimer>
#include <QtQml/qqmlregistration.h>

#include <vector>

namespace quarry::ui {

// What the UI shows about the last run of one editor tab (UX.md section 3, "Ejecucion"): the
// status bar line, the summary of the Results tab, the Messages and the error to underline.
// QueryController owns it and is the only one that changes it; QML only reads.
//
// The rows of the result the grid shows live in results() (H1.7).
class QueryState : public QObject
{
    Q_OBJECT
    QML_ANONYMOUS

    // "idle" | "running" | "done" | "cancelled" | "failed"
    Q_PROPERTY(QString state READ state NOTIFY changed FINAL)
    Q_PROPERTY(bool running READ running NOTIFY changed FINAL)
    // "Running… 00:03", "120 rows · 15 ms", "3 rows affected · 4 ms", "Query cancelled"...
    Q_PROPERTY(QString statusText READ statusText NOTIFY changed FINAL)
    Q_PROPERTY(QString elapsedText READ elapsedText NOTIFY changed FINAL)
    Q_PROPERTY(bool hasSummary READ hasSummary NOTIFY changed FINAL)
    Q_PROPERTY(qint64 rows READ rows NOTIFY changed FINAL)
    Q_PROPERTY(qint64 affectedRows READ affectedRows NOTIFY changed FINAL) // -1 = none
    Q_PROPERTY(qint64 elapsedMs READ elapsedMs NOTIFY changed FINAL)
    Q_PROPERTY(QStringList columns READ columns NOTIFY changed FINAL)
    Q_PROPERTY(bool atEnd READ atEnd NOTIFY changed FINAL)
    Q_PROPERTY(quarry::ui::QueryMessagesModel *messages READ messages CONSTANT FINAL)
    // The rows of the selected result tab (an empty model when it is a message or an error). A
    // data tab has no result tabs: this is its table.
    Q_PROPERTY(quarry::ui::ResultTableModel *results READ results NOTIFY currentResultChanged FINAL)
    // One entry per statement of the last run of a query tab, and the selected one (-1 = none).
    Q_PROPERTY(quarry::ui::ResultSetsModel *sets READ sets CONSTANT FINAL)
    Q_PROPERTY(int currentResult READ currentResult WRITE setCurrentResult NOTIFY
                   currentResultChanged FINAL)
    // What the selected entry says ("" for rows).
    Q_PROPERTY(QString currentKind READ currentKind NOTIFY currentResultChanged FINAL)
    Q_PROPERTY(QString currentTitle READ currentTitle NOTIFY currentResultChanged FINAL)
    Q_PROPERTY(QString currentText READ currentText NOTIFY currentResultChanged FINAL)
    Q_PROPERTY(QString currentDetail READ currentDetail NOTIFY currentResultChanged FINAL)
    Q_PROPERTY(int currentLine READ currentLine NOTIFY currentResultChanged FINAL)
    Q_PROPERTY(int currentColumn READ currentColumn NOTIFY currentResultChanged FINAL)
    // Panel tabs the user closed since the last run: Messages, Plan and the empty Results one.
    Q_PROPERTY(bool messagesClosed READ messagesClosed NOTIFY closedChanged FINAL)
    Q_PROPERTY(bool planClosed READ planClosed NOTIFY closedChanged FINAL)
    Q_PROPERTY(bool emptyClosed READ emptyClosed NOTIFY closedChanged FINAL)
    // The Results panel of this tab: whether it is open and what is in front ("results" |
    // "messages" | "plan"). A statement message opens it; a data tab only for errors and notices.
    Q_PROPERTY(bool panelOpen READ panelOpen WRITE setPanelOpen NOTIFY panelOpenChanged FINAL)
    Q_PROPERTY(QString pane READ pane WRITE setPane NOTIFY paneChanged FINAL)
    // The pending changes of a data tab (inactive for a query tab). Its rows are the ones of
    // results() plus the new ones; the grid of a data tab shows this model.
    Q_PROPERTY(quarry::ui::TableEditModel *edits READ edits CONSTANT FINAL)
    // The query plan of the last Explain of this tab. It outlives normal runs (until the next
    // Explain, or until the tab's connection changes).
    Q_PROPERTY(quarry::ui::PlanModel *plan READ plan CONSTANT FINAL)
    // "Count rows" of a data tab: a COUNT(*) of the view is running / its exact total (-1 = not
    // counted for this view) / why it failed ("" = no failure). A new load of the view clears them.
    Q_PROPERTY(bool counting READ counting NOTIFY countChanged FINAL)
    Q_PROPERTY(qint64 countedTotal READ countedTotal NOTIFY countChanged FINAL)
    Q_PROPERTY(QString countError READ countError NOTIFY countChanged FINAL)
    // A data tab opened by "Go to related row" (H11 phase 4): "Filtered from orders.customer_id =
    // 5",
    // "" for any other view. Shown under the bar with a "Clear" button.
    Q_PROPERTY(QString filterOrigin READ filterOrigin NOTIFY filterOriginChanged FINAL)
    // The error to underline: offset and length in the tab's text, 1-based line and column.
    // -1 = none.
    Q_PROPERTY(int errorOffset READ errorOffset NOTIFY errorChanged FINAL)
    Q_PROPERTY(int errorLength READ errorLength NOTIFY errorChanged FINAL)
    Q_PROPERTY(int errorLine READ errorLine NOTIFY errorChanged FINAL)
    Q_PROPERTY(int errorColumn READ errorColumn NOTIFY errorChanged FINAL)
    // The last operation failed because the server or the network closed the session.
    Q_PROPERTY(bool connectionLost READ connectionLost NOTIFY connectionLostChanged FINAL)
    // Manual transactions (H24). manualTransaction: the tab is in manual mode (a run begins a
    // transaction); transactionOpen: one is open on the session; pendingStatements: how many
    // statements ran in it; transactionText: "3 statements pending" ("" in auto-commit mode);
    // transactionNote: an engine caveat for the UI ("" = none), e.g. MySQL commits at DDL.
    Q_PROPERTY(bool manualTransaction READ manualTransaction NOTIFY transactionChanged FINAL)
    Q_PROPERTY(bool transactionOpen READ transactionOpen NOTIFY transactionChanged FINAL)
    Q_PROPERTY(int pendingStatements READ pendingStatements NOTIFY transactionChanged FINAL)
    Q_PROPERTY(QString transactionText READ transactionText NOTIFY transactionChanged FINAL)
    Q_PROPERTY(QString transactionNote READ transactionNote NOTIFY transactionChanged FINAL)

public:
    enum class State { Idle, Running, Done, Cancelled, Failed };

    explicit QueryState(QObject *parent = nullptr);

    QString state() const;
    bool running() const { return m_state == State::Running; }
    QString statusText() const;
    QString elapsedText() const;
    bool hasSummary() const { return m_hasSummary; }
    qint64 rows() const { return m_rows; }
    qint64 affectedRows() const { return m_affected; }
    qint64 elapsedMs() const { return m_elapsedMs; }
    QStringList columns() const { return m_columns; }
    bool atEnd() const { return m_atEnd; }
    QueryMessagesModel *messages() { return &m_messages; }
    ResultTableModel *results();
    // The model the running statement reads into (what "more rows" asks too).
    ResultTableModel *liveResults() { return m_live; }
    ResultSetsModel *sets() { return &m_sets; }
    int currentResult() const { return m_currentResult; }
    void setCurrentResult(int row);
    QString currentKind() const;
    QString currentTitle() const;
    QString currentText() const;
    QString currentDetail() const;
    int currentLine() const;
    int currentColumn() const;
    // The statement behind the selected rows, nullptr when there are no result tabs.
    const ResultSet *currentSet() const { return m_sets.at(m_currentResult); }
    bool messagesClosed() const { return m_messagesClosed; }
    bool planClosed() const { return m_planClosed; }
    bool emptyClosed() const { return m_emptyClosed; }
    Q_INVOKABLE void closeResult(int row);
    Q_INVOKABLE void closeMessages();
    Q_INVOKABLE void closePlan();
    Q_INVOKABLE void closeEmpty();
    Q_INVOKABLE void reopenTabs();
    // A new result tab for a statement that returns rows, selected; its model is the live one.
    ResultTableModel *addRows(int number, const QString &sql, const QVariantList &parameters);
    // A new result tab without rows, selected.
    void addNote(ResultSet set);
    // At the end of a run: the last rows stay in front, else the last tab.
    void selectFinal();
    bool panelOpen() const { return m_panelOpen; }
    void setPanelOpen(bool open);
    QString pane() const { return m_pane; }
    void setPane(const QString &pane);
    TableEditModel *edits() { return &m_edits; }
    PlanModel *plan() { return &m_plan; }
    bool counting() const { return m_counting; }
    qint64 countedTotal() const { return m_countedTotal; }
    QString countError() const { return m_countError; }
    QString filterOrigin() const { return m_filterOrigin; }
    int errorOffset() const { return m_errorOffset; }
    int errorLength() const { return m_errorLength; }
    int errorLine() const { return m_errorLine; }
    int errorColumn() const { return m_errorColumn; }
    bool connectionLost() const { return m_connectionLost; }
    void setConnectionLost(bool lost)
    {
        if (lost != m_connectionLost) {
            m_connectionLost = lost;
            emit connectionLostChanged();
        }
    }
    bool manualTransaction() const { return m_manual; }
    bool transactionOpen() const { return m_txOpen; }
    int pendingStatements() const { return m_txStatements; }
    QString transactionText() const;
    QString transactionNote() const { return m_txNote; }
    void setTransaction(bool manual, bool open, int statements, const QString &note);

    // Seconds since begin() (whole seconds, as the status bar shows them).
    int elapsedSeconds() const;
    // "120 rows", "3 rows affected" or "Done" for the summary; no time.
    QString resultText() const;

    // Controller side.
    // Running, with the previous summary, messages and error cleared. keepResults: the rows of the
    // grid stay (an Explain shows its own tab and leaves the last result where it was).
    // append: the result tabs and messages stay, and the new tabs are numbered after them.
    void begin(bool keepResults = false, bool append = false);
    int numberBase() const { return m_numberBase; }
    void setSummary(qint64 rows, qint64 affected, qint64 elapsedMs, const QStringList &columns,
                    bool atEnd);
    void finish(State state);
    void reset(); // back to idle (the connection of the tab changed)
    void setError(int offset, int length, int line, int column);
    Q_INVOKABLE void clearError();
    // The row count of the view: running, done (total >= 0) or failed (error set); all clear = not
    // counted.
    void setCount(bool counting, qint64 total, const QString &error);
    void setFilterOrigin(const QString &text);

signals:
    void changed();
    void currentResultChanged();
    void closedChanged();
    // A result model wants more rows.
    void fetchRequested(qsizetype rows);
    void countChanged();
    void panelOpenChanged();
    void paneChanged();
    void filterOriginChanged();
    void errorChanged();
    void connectionLostChanged();
    void transactionChanged();

private:
    void clearSets();

    bool m_manual = false;
    bool m_txOpen = false;
    int m_txStatements = 0;
    QString m_txNote;
    State m_state = State::Idle;
    bool m_hasSummary = false;
    qint64 m_rows = 0;
    qint64 m_affected = -1;
    qint64 m_elapsedMs = 0;
    QStringList m_columns;
    bool m_atEnd = true;
    bool m_counting = false;
    qint64 m_countedTotal = -1;
    QString m_countError;
    QString m_filterOrigin;
    int m_errorOffset = -1;
    int m_errorLength = 0;
    int m_errorLine = 0;
    int m_numberBase = 0; // highest result number before the current run
    bool m_connectionLost = false;
    int m_errorColumn = 0;
    QElapsedTimer m_clock;
    QTimer m_tick;
    QueryMessagesModel m_messages;
    ResultTableModel m_results;
    ResultTableModel m_none; // what results() is for a tab without rows
    ResultSetsModel m_sets;
    ResultTableModel *m_live = &m_results;
    // shortcut: every statement of a run keeps its first page, cap them if scripts with
    // hundreds of SELECTs turn out to matter.
    std::vector<ResultTableModel *> m_extra; // of the run, beside m_results (children of this)
    int m_currentResult = -1;
    bool m_resultsTaken = false; // m_results already belongs to a result tab of this run
    bool m_messagesClosed = false;
    bool m_planClosed = false;
    bool m_emptyClosed = false;
    bool m_panelOpen = false;
    QString m_pane = QStringLiteral("results");
    TableEditModel m_edits; // after m_results: it connects to it
    PlanModel m_plan;
};

} // namespace quarry::ui
