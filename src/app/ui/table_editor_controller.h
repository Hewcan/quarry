#pragma once

#include "table_draft_model.h"

#include <quarry/ddl_builder.h>
#include <quarry/object_path.h>
#include <quarry/provider_api.h>
#include <quarry/result.h>
#include <quarry/session.h>

#include <QList>
#include <QMetaObject>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QtQml/qqmlregistration.h>

#include <vector>

namespace quarry::ui {

class ConnectionController;

// The table editor (H31, ARCHITECTURE §6.16): a form over the columns, indexes and foreign keys of a
// table that does not exist yet or that was read with Session::describe on the tree's metadata
// session. review() checks the form and turns it into SQL with DdlBuilder; apply() sends exactly the
// statements review() left in `statements`, in one transaction (Session::applyChanges), so what is
// shown is what runs. What an engine cannot change is in ISqlDialect::tableDdl(); the form disables
// it and says why.
//
// Rows of the models:
//   columns      {original ("" = new), name, type, notNull, primaryKey, defaultValue}
//   indexes      {source (-1 = new), name, columns ("a, b"), unique, removable}
//   foreignKeys  {source (-1 = new), name, columns, target, targetText, targetColumns, removable}
//                with target -1 = not chosen, 0 = this table, n = targets[n - 1]
class TableEditorController : public QObject
{
    Q_OBJECT
    QML_ELEMENT

    Q_PROPERTY(quarry::ui::ConnectionController *connections READ connections WRITE setConnections
                   NOTIFY connectionsChanged FINAL)
    // "idle" | "loading" | "ready" | "failed" (could not be read) | "applying"
    Q_PROPERTY(QString state READ state NOTIFY stateChanged FINAL)
    Q_PROPERTY(bool creating READ creating NOTIFY stateChanged FINAL)
    // Where the table is or goes: the database or "database.schema".
    Q_PROPERTY(QString scopeText READ scopeText NOTIFY stateChanged FINAL)
    Q_PROPERTY(QString originalName READ originalName NOTIFY stateChanged FINAL)
    Q_PROPERTY(QString connectionName READ connectionName NOTIFY stateChanged FINAL)
    Q_PROPERTY(bool production READ production NOTIFY stateChanged FINAL)
    // What the form may change of what is there already (all of it in a new table).
    Q_PROPERTY(bool alterColumns READ alterColumns NOTIFY stateChanged FINAL)
    Q_PROPERTY(bool alterConstraints READ alterConstraints NOTIFY stateChanged FINAL)
    Q_PROPERTY(QString commonTypes READ commonTypes NOTIFY stateChanged FINAL)
    Q_PROPERTY(QStringList targets READ targets NOTIFY stateChanged FINAL)

    Q_PROPERTY(QString tableName READ tableName WRITE setTableName NOTIFY tableNameChanged FINAL)
    Q_PROPERTY(quarry::ui::TableDraftModel *columns READ columns CONSTANT FINAL)
    Q_PROPERTY(quarry::ui::TableDraftModel *indexes READ indexes CONSTANT FINAL)
    Q_PROPERTY(quarry::ui::TableDraftModel *foreignKeys READ foreignKeys CONSTANT FINAL)

    // The form was touched: closing it loses work.
    Q_PROPERTY(bool dirty READ dirty NOTIFY dirtyChanged FINAL)

    // What review() left: the SQL to run, and the columns that go with their data. Empty while the
    // form is being edited.
    Q_PROPERTY(QStringList statements READ statements NOTIFY reviewChanged FINAL)
    Q_PROPERTY(QStringList droppedColumns READ droppedColumns NOTIFY reviewChanged FINAL)
    // Why review() refused the form, or why the last read or apply failed.
    Q_PROPERTY(QString errorMessage READ errorMessage NOTIFY errorChanged FINAL)
    Q_PROPERTY(QString errorHint READ errorHint NOTIFY errorChanged FINAL)
    Q_PROPERTY(QString errorDetail READ errorDetail NOTIFY errorChanged FINAL)

public:
    explicit TableEditorController(QObject *parent = nullptr);

    ConnectionController *connections() const { return m_connections; }
    void setConnections(ConnectionController *connections);

    QString state() const;
    bool creating() const { return m_table.isEmpty(); }
    QString scopeText() const { return m_scope.join(QLatin1Char('.')); }
    QString originalName() const { return m_table; }
    QString connectionName() const { return m_connectionName; }
    bool production() const { return m_production; }
    bool alterColumns() const { return creating() || m_can.alterColumns; }
    bool alterConstraints() const { return creating() || m_can.alterConstraints; }
    QString commonTypes() const;
    QStringList targets() const { return m_targets; }
    QString tableName() const { return m_tableName; }
    void setTableName(const QString &name);
    TableDraftModel *columns() { return &m_columns; }
    TableDraftModel *indexes() { return &m_indexes; }
    TableDraftModel *foreignKeys() { return &m_foreignKeys; }
    bool dirty() const { return m_dirty; }
    QStringList statements() const { return m_statements; }
    QStringList droppedColumns() const { return m_droppedColumns; }
    QString errorMessage() const { return m_errorMessage; }
    QString errorHint() const { return m_errorHint; }
    QString errorDetail() const { return m_errorDetail; }

    // Starts the form of a new table in `scope` (a database or schema), or of the table `scope` +
    // `table`. The connection has to be open in the tree. Refused (false) while a change runs.
    Q_INVOKABLE bool openFor(const QString &connectionId, const QStringList &scope,
                             const QString &table);
    // Forgets the form (the dialog closed). A change that is running is stopped and rolled back.
    Q_INVOKABLE void close();

    Q_INVOKABLE void addColumn();
    Q_INVOKABLE void addIndex();
    Q_INVOKABLE void addForeignKey();
    // A key column is NOT NULL, unless it exists and the engine cannot change that.
    Q_INVOKABLE void setPrimaryKey(int row, bool primaryKey);

    // Checks the form and fills `statements`; false with errorMessage when something is missing.
    Q_INVOKABLE bool review();
    // Back to the form.
    Q_INVOKABLE void edit();
    // Runs `statements`. In production `typedName` has to be the connection's name. Ends with
    // applied() or applyFailed().
    Q_INVOKABLE bool apply(const QString &typedName);
    // Stops the change that is running; it is rolled back and ends with applyFailed().
    Q_INVOKABLE void cancel();

signals:
    void connectionsChanged();
    void stateChanged();
    void tableNameChanged();
    void dirtyChanged();
    void reviewChanged();
    void errorChanged();
    // `parts` is the table as it is now; `before` as it was (empty when it is new).
    void applied(const QString &connectionId, const QStringList &parts, const QStringList &before);
    void applyFailed();

private:
    enum class State { Idle, Loading, Ready, Failed, Applying };

    void setState(State state);
    void setDirty(bool dirty);
    void onEdited(); // by the user: what fills the form does it before the state is Ready
    void setError(const QString &message, const QString &hint = {}, const QString &detail = {});
    void attach(Session *session);
    void detach();
    void failLoading(const Error &error);
    void finishLoading();
    void fillForm();
    void onChildren(quint64 id, const std::vector<SchemaNode> &nodes);
    void onApplied();
    void onApplyFailed(int statement, const Error &error);
    ObjectPath tablePath(const QString &name) const;
    // The table the form describes; the message of the first problem, "" when there is none.
    QString readForm(TableChange &change) const;

    ConnectionController *m_connections = nullptr;
    TableDraftModel m_columns;
    TableDraftModel m_indexes;
    TableDraftModel m_foreignKeys;

    State m_state = State::Idle;
    QString m_connectionId;
    QString m_connectionName;
    QString m_providerId;
    bool m_dirty = false;
    bool m_production = false;
    const ISqlDialect *m_dialect = nullptr; // of the loaded plugin, which outlives the form
    TableDdl m_can;
    QStringList m_scope;
    ObjectKind m_scopeKind = ObjectKind::Database;
    QString m_table; // "" = a new one
    QString m_tableName;
    TableDetails m_before;
    QStringList m_targets; // the other tables of the scope

    QPointer<Session> m_session; // the one the requests below were sent to
    QList<QMetaObject::Connection> m_links;
    quint64 m_describing = 0;
    quint64 m_listing = 0;

    QStringList m_statements;
    QStringList m_droppedColumns;
    QStringList m_reviewedParts; // the table once m_statements have run
    QString m_errorMessage;
    QString m_errorHint;
    QString m_errorDetail;
};

} // namespace quarry::ui
