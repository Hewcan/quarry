#include "table_editor_controller.h"

#include "connection_controller.h"
#include "schema_tree_model.h"
#include "structure_controller.h"

#include <quarry/change_set.h>

#include <QUuid>

#include <algorithm>

namespace quarry::ui {

namespace {

const QString kOriginal = QStringLiteral("original");
const QString kSource = QStringLiteral("source");
const QString kName = QStringLiteral("name");
const QString kType = QStringLiteral("type");
const QString kNotNull = QStringLiteral("notNull");
const QString kPrimaryKey = QStringLiteral("primaryKey");
const QString kDefault = QStringLiteral("defaultValue");
const QString kColumns = QStringLiteral("columns");
const QString kUnique = QStringLiteral("unique");
const QString kRemovable = QStringLiteral("removable");
const QString kTarget = QStringLiteral("target");
const QString kTargetText = QStringLiteral("targetText");
const QString kTargetColumns = QStringLiteral("targetColumns");

// "a, b" -> {a, b}. shortcut: a column with a comma in its name cannot be written here; use a
// column chooser if somebody needs it.
QStringList splitNames(const QString &text)
{
    QStringList out;
    for (const QString &part : text.split(QLatin1Char(',')))
        if (const QString name = part.trimmed(); !name.isEmpty())
            out << name;
    return out;
}

// Spaces around a typed name are a slip; those of a name that is there already are part of it.
QString typedName(const QString &text, const QString &original)
{
    return text == original ? text : text.trimmed();
}

} // namespace

TableEditorController::TableEditorController(QObject *parent)
    : QObject(parent)
    , m_columns(this)
    , m_indexes(this)
    , m_foreignKeys(this)
{
    for (TableDraftModel *model : { &m_columns, &m_indexes, &m_foreignKeys })
        connect(model, &TableDraftModel::changed, this, &TableEditorController::onEdited);
}

void TableEditorController::onEdited()
{
    if (m_state == State::Ready)
        setDirty(true);
}

void TableEditorController::setDirty(bool dirty)
{
    if (dirty == m_dirty)
        return;
    m_dirty = dirty;
    emit dirtyChanged();
}

void TableEditorController::setConnections(ConnectionController *connections)
{
    if (connections == m_connections)
        return;
    m_connections = connections;
    if (m_connections != nullptr)
        connect(m_connections, &QObject::destroyed, this, [this] { m_connections = nullptr; });
    emit connectionsChanged();
}

QString TableEditorController::state() const
{
    switch (m_state) {
    case State::Idle:
        return QStringLiteral("idle");
    case State::Loading:
        return QStringLiteral("loading");
    case State::Ready:
        return QStringLiteral("ready");
    case State::Failed:
        return QStringLiteral("failed");
    case State::Applying:
        return QStringLiteral("applying");
    }
    return {};
}

void TableEditorController::setState(State state)
{
    m_state = state;
    emit stateChanged();
}

void TableEditorController::setError(const QString &message, const QString &hint,
                                     const QString &detail)
{
    if (message == m_errorMessage && hint == m_errorHint && detail == m_errorDetail)
        return;
    m_errorMessage = message;
    m_errorHint = hint;
    m_errorDetail = detail;
    emit errorChanged();
}

void TableEditorController::setTableName(const QString &name)
{
    if (name == m_tableName)
        return;
    m_tableName = name;
    emit tableNameChanged();
    onEdited();
}

QString TableEditorController::commonTypes() const
{
    return m_providerId == QLatin1String("sqlite")
        ? QStringLiteral("INTEGER, TEXT, REAL, NUMERIC, BLOB")
        : QStringLiteral("integer, bigint, bigserial, text, varchar(100), numeric(10, 2), boolean, "
                         "date, timestamptz, uuid, jsonb");
}

ObjectPath TableEditorController::tablePath(const QString &name) const
{
    return ObjectPath { m_scope + QStringList { name }, ObjectKind::Table };
}

// ---- reading -----------------------------------------------------------------------------------

// NOLINTBEGIN(clang-analyzer-cplusplus.NewDelete): QPointer false positive
void TableEditorController::detach()
{
    for (const QMetaObject::Connection &link : std::as_const(m_links))
        disconnect(link);
    m_links.clear();
    m_session = nullptr;
    m_describing = 0;
    m_listing = 0;
}

void TableEditorController::attach(Session *session)
{
    detach();
    m_session = session;
    m_links << connect(session, &Session::described, this,
                       [this](quint64 id, const ObjectPath &, const TableDetails &details) {
                           if (id != m_describing)
                               return;
                           m_describing = 0;
                           m_before = details;
                           finishLoading();
                       });
    m_links << connect(session, &Session::describeFailed, this,
                       [this](quint64 id, const ObjectPath &, const Error &error) {
                           if (id == m_describing)
                               failLoading(error);
                       });
    m_links << connect(session, &Session::childrenReady, this,
                       [this](quint64 id, const ObjectPath &,
                              const std::vector<SchemaNode> &nodes) { onChildren(id, nodes); });
    m_links << connect(session, &Session::childrenFailed, this,
                       [this](quint64 id, const ObjectPath &, const Error &error) {
                           if (id == m_listing)
                               failLoading(error);
                       });
    m_links << connect(session, &Session::changesApplied, this, [this] { onApplied(); });
    m_links << connect(
        session, &Session::changesFailed, this,
        [this](int statement, const Error &error) { onApplyFailed(statement, error); });
    const auto gone = [this] {
        const Error error { ErrorKind::Connection, tr("The connection was closed."), {}, {}, {} };
        if (m_state == State::Loading)
            failLoading(error);
        else if (m_state == State::Applying)
            onApplyFailed(-1, error);
    };
    m_links << connect(session, &Session::closed, this, gone);
    m_links << connect(session, &QObject::destroyed, this, gone);
}

bool TableEditorController::openFor(const QString &connectionId, const QStringList &scope,
                                    const QString &table)
{
    if (m_state == State::Applying)
        return false;
    close();
    m_connectionId = connectionId;
    m_scope = scope;
    m_table = table;
    setTableName(table);

    const auto profile = m_connections != nullptr
        ? m_connections->model()->profile(QUuid::fromString(connectionId))
        : std::nullopt;
    Session *session = profile ? m_connections->tree()->metadataSession(connectionId) : nullptr;
    IDatabaseProvider *provider
        = session != nullptr ? m_connections->providerNow(profile->providerId) : nullptr;
    if (provider == nullptr) {
        failLoading(Error { ErrorKind::Connection,
                            tr("The connection is not open. Open it in the tree, then try again."),
                            {},
                            {},
                            {} });
        return true;
    }
    m_connectionName = profile->name;
    m_production = profile->production;
    m_providerId = profile->providerId;
    m_dialect = &provider->dialect();
    m_can = m_dialect->tableDdl();
    if (!m_can.supported || scope.isEmpty()) {
        failLoading(Error {
            ErrorKind::Unsupported, tr("Tables cannot be edited in this engine."), {}, {}, {} });
        return true;
    }
    m_scopeKind = provider->info().caps.testFlag(Capability::Schemas) ? ObjectKind::Schema
                                                                      : ObjectKind::Database;
    attach(session);
    m_listing = session->children(ObjectPath { scope, m_scopeKind });
    if (!creating())
        m_describing = session->describe(tablePath(table));
    setState(State::Loading);
    return true;
}

// The tables a foreign key can point to: under the scope itself, or in its folder "Tables".
// NOLINTEND(clang-analyzer-cplusplus.NewDelete)

void TableEditorController::onChildren(quint64 id, const std::vector<SchemaNode> &nodes)
{
    if (id != m_listing || m_session == nullptr)
        return;
    for (const SchemaNode &node : nodes) {
        if (node.path.kind == ObjectKind::Folder
            && node.path.parts == m_scope + QStringList { QStringLiteral("Tables") }) {
            m_listing = m_session->children(node.path);
            return;
        }
        if (const QString name = node.path.parts.value(node.path.parts.size() - 1);
            node.path.kind == ObjectKind::Table && name != m_table)
            m_targets << name;
    }
    m_listing = 0;
    finishLoading();
}

void TableEditorController::failLoading(const Error &error)
{
    detach();
    setError(error.message, {}, error.detail);
    setState(State::Failed);
}

void TableEditorController::finishLoading()
{
    if (m_state != State::Loading || m_describing != 0 || m_listing != 0)
        return;
    detach();
    fillForm();
    setState(State::Ready);
}

void TableEditorController::fillForm()
{
    if (creating()) {
        addColumn();
        m_columns.set(0, kName, QStringLiteral("id"));
        m_columns.set(0, kType, QStringLiteral("integer"));
        setPrimaryKey(0, true);
        return;
    }
    const QStringList key = m_before.primaryKey.value_or(QStringList());
    QVariantList columns;
    for (const ColumnDef &c : m_before.columns)
        columns << QVariantMap { { kOriginal, c.name },
                                 { kName, c.name },
                                 { kType, c.nativeType },
                                 { kNotNull, !c.nullable },
                                 { kPrimaryKey, key.contains(c.name) },
                                 { kDefault, c.defaultExpression } };
    m_columns.reset(columns);
    QVariantList indexes;
    for (const IndexDef &index : m_before.indexes)
        indexes << QVariantMap { { kSource, indexes.size() },
                                 { kName, index.name },
                                 { kColumns, index.columns.join(QStringLiteral(", ")) },
                                 { kUnique, index.unique },
                                 { kRemovable, m_can.alterConstraints || !index.constraint } };
    m_indexes.reset(indexes);
    QVariantList keys;
    for (const ForeignKeyDef &fk : m_before.foreignKeys)
        keys << QVariantMap { { kSource, keys.size() },
                              { kName, fk.name },
                              { kColumns, fk.columns.join(QStringLiteral(", ")) },
                              { kTarget, -1 },
                              { kTargetText, StructureController::displayName(fk.referencedTable) },
                              { kTargetColumns, fk.referencedColumns.join(QStringLiteral(", ")) },
                              { kRemovable, m_can.alterConstraints } };
    m_foreignKeys.reset(keys);
}

void TableEditorController::close()
{
    if (m_state == State::Applying) {
        cancel(); // the end (applied or applyFailed) still arrives
        return;
    }
    detach();
    m_dialect = nullptr;
    m_can = {};
    m_table.clear();
    m_scope.clear();
    m_before = {};
    m_targets.clear();
    m_connectionName.clear();
    m_providerId.clear();
    m_production = false;
    setTableName({});
    m_columns.reset({});
    m_indexes.reset({});
    m_foreignKeys.reset({});
    edit();
    setDirty(false);
    setState(State::Idle);
}

// ---- the form ----------------------------------------------------------------------------------

void TableEditorController::addColumn()
{
    m_columns.append({ { kOriginal, QString() },
                       { kName, QString() },
                       { kType, QString() },
                       { kNotNull, false },
                       { kPrimaryKey, false },
                       { kDefault, QString() } });
}

void TableEditorController::addIndex()
{
    m_indexes.append({ { kSource, -1 },
                       { kName, QString() },
                       { kColumns, QString() },
                       { kUnique, false },
                       { kRemovable, true } });
}

void TableEditorController::addForeignKey()
{
    m_foreignKeys.append({ { kSource, -1 },
                           { kName, QString() },
                           { kColumns, QString() },
                           { kTarget, -1 },
                           { kTargetText, QString() },
                           { kTargetColumns, QString() },
                           { kRemovable, true } });
}

void TableEditorController::setPrimaryKey(int row, bool primaryKey)
{
    m_columns.set(row, kPrimaryKey, primaryKey);
    if (primaryKey && alterColumns())
        m_columns.set(row, kNotNull, true);
}

QString TableEditorController::readForm(TableChange &change) const
{
    const QString name = typedName(m_tableName, m_table);
    if (name.isEmpty())
        return tr("Give the table a name.");
    change.table = tablePath(creating() ? name : m_table);
    change.newName = creating() ? QString() : name;
    change.before = m_before;
    change.after = m_before;
    change.after.columns.clear();
    change.after.indexes.clear();
    change.after.foreignKeys.clear();

    // ---- columns ----
    QStringList names;
    QStringList key; // in the order it has, then what was ticked now
    const QStringList currentKey = m_before.primaryKey.value_or(QStringList());
    QStringList keyNow(currentKey.size(), QString());
    for (const QVariant &row : m_columns.rows()) {
        const QVariantMap entry = row.toMap();
        const QString original = entry.value(kOriginal).toString();
        ColumnDef column;
        if (!original.isEmpty())
            column = *std::ranges::find(m_before.columns, original, &ColumnDef::name);
        column.name = typedName(entry.value(kName).toString(), original);
        column.nativeType = typedName(entry.value(kType).toString(), column.nativeType);
        column.nullable = !entry.value(kNotNull).toBool();
        column.defaultExpression
            = typedName(entry.value(kDefault).toString(), column.defaultExpression);
        if (column.name.isEmpty())
            return tr("Column %1 has no name.").arg(names.size() + 1);
        if (names.contains(column.name))
            return tr("There are two columns called “%1”.").arg(column.name);
        // A column of SQLite can have no type; one that is written here has to say it.
        if (column.nativeType.isEmpty() && (original.isEmpty() || alterColumns()))
            return tr("Column “%1” has no type.").arg(column.name);
        if (original.isEmpty() && !creating() && !m_can.alterColumns && !column.nullable
            && column.defaultExpression.isEmpty())
            return tr("Column “%1” is NOT NULL: give it a default value for the rows the table "
                      "already has.")
                .arg(column.name);
        names << column.name;
        change.originalColumns << original;
        if (entry.value(kPrimaryKey).toBool()) {
            if (const qsizetype at = currentKey.indexOf(original); at >= 0)
                keyNow[at] = column.name;
            else
                key << column.name;
        }
        change.after.columns.push_back(std::move(column));
    }
    if (names.isEmpty())
        return tr("A table needs at least one column.");
    keyNow.removeAll(QString());
    key = keyNow + key;
    change.after.primaryKey = key.isEmpty() ? std::nullopt : std::optional(key);

    const auto unknown = [&names](const QStringList &used) {
        const auto it = std::ranges::find_if(
            used, [&](const QString &column) { return !names.contains(column); });
        return it == used.end() ? QString() : *it;
    };
    // The column of `used` (names from before) that is no longer in the form.
    const auto gone = [&change](const QStringList &used) {
        const auto it = std::ranges::find_if(used, [&](const QString &column) {
            return !column.isEmpty() && !change.originalColumns.contains(column);
        });
        return it == used.end() ? QString() : *it;
    };
    if (!m_can.alterConstraints && !gone(currentKey).isEmpty())
        return tr("Column “%1” is part of the primary key, so it cannot be deleted in this engine.")
            .arg(gone(currentKey));

    // What stays of the table carries the new names of the renamed columns (see TableChange).
    const auto renamed = [this, &change](QStringList columns) {
        for (QString &column : columns) {
            const qsizetype at = change.originalColumns.indexOf(column);
            if (at >= 0
                && std::ranges::find(m_before.columns, column, &ColumnDef::name)
                    != m_before.columns.end())
                column = change.after.columns.at(static_cast<size_t>(at)).name;
        }
        return columns;
    };

    // ---- indexes ----
    for (const QVariant &row : m_indexes.rows()) {
        const QVariantMap entry = row.toMap();
        if (const int source = entry.value(kSource).toInt(); source >= 0) {
            const IndexDef &index = m_before.indexes.at(static_cast<size_t>(source));
            // An expression ("lower(name)") is no column: whether it can stay, the engine says.
            for (const ColumnDef &c : m_before.columns) {
                if (change.originalColumns.contains(c.name)
                    || (!index.columns.contains(c.name) && !index.dependsOn.contains(c.name)))
                    continue;
                if (index.constraint && !m_can.alterConstraints)
                    return tr("Column “%1” has a UNIQUE constraint, which this engine cannot "
                              "remove, so the column cannot be deleted.")
                        .arg(c.name);
                return tr("Column “%1” is used by the index “%2”. Remove the index first.")
                    .arg(c.name, index.name);
            }
            IndexDef kept = index;
            kept.columns = renamed(kept.columns);
            change.after.indexes.push_back(std::move(kept));
            continue;
        }
        IndexDef index;
        index.name = entry.value(kName).toString().trimmed();
        index.columns = splitNames(entry.value(kColumns).toString());
        index.unique = entry.value(kUnique).toBool();
        if (index.name.isEmpty())
            return tr("An index has no name.");
        if (index.columns.isEmpty())
            return tr("The index “%1” has no columns.").arg(index.name);
        if (const QString column = unknown(index.columns); !column.isEmpty())
            return tr("The index “%1” uses “%2”, which is not a column of the table.")
                .arg(index.name, column);
        change.after.indexes.push_back(std::move(index));
    }

    // ---- foreign keys ----
    for (const QVariant &row : m_foreignKeys.rows()) {
        const QVariantMap entry = row.toMap();
        if (const int source = entry.value(kSource).toInt(); source >= 0) {
            const ForeignKeyDef &fk = m_before.foreignKeys.at(static_cast<size_t>(source));
            if (const QString column = gone(fk.columns); !column.isEmpty())
                return m_can.alterConstraints
                    ? tr("Column “%1” is used by a foreign key. Remove the foreign key first.")
                          .arg(column)
                    : tr("Column “%1” is used by a foreign key, so it cannot be deleted in this "
                         "engine.")
                          .arg(column);
            ForeignKeyDef kept = fk;
            kept.columns = renamed(kept.columns);
            if (kept.referencedTable.parts == change.table.parts)
                kept.referencedColumns = renamed(kept.referencedColumns);
            change.after.foreignKeys.push_back(std::move(kept));
            continue;
        }
        ForeignKeyDef fk;
        fk.name = entry.value(kName).toString().trimmed();
        fk.columns = splitNames(entry.value(kColumns).toString());
        fk.referencedColumns = splitNames(entry.value(kTargetColumns).toString());
        const int target = entry.value(kTarget).toInt();
        if (fk.columns.isEmpty())
            return tr("A foreign key has no columns.");
        if (const QString column = unknown(fk.columns); !column.isEmpty())
            return tr("A foreign key uses “%1”, which is not a column of the table.").arg(column);
        if (target < 0 || target > m_targets.size())
            return tr("Choose the table the foreign key of “%1” points to.")
                .arg(fk.columns.join(QStringLiteral(", ")));
        if (!fk.referencedColumns.isEmpty() && fk.referencedColumns.size() != fk.columns.size())
            return tr("The foreign key of “%1” needs as many columns on both sides.")
                .arg(fk.columns.join(QStringLiteral(", ")));
        fk.referencedTable = target == 0 ? change.table : tablePath(m_targets.at(target - 1));
        change.after.foreignKeys.push_back(std::move(fk));
    }
    return {};
}

// ---- review and apply --------------------------------------------------------------------------

bool TableEditorController::review()
{
    if (m_state != State::Ready)
        return false;
    edit();
    TableChange change;
    if (const QString problem = readForm(change); !problem.isEmpty()) {
        setError(problem);
        return false;
    }
    QStringList statements;
    if (creating()) {
        statements = DdlBuilder::createStatements(*m_dialect, change.table, change.after);
    } else {
        auto built = DdlBuilder::alterStatements(*m_dialect, change);
        if (!built) {
            // The form leaves out the rest of what an engine cannot do.
            setError(
                tr("These changes cannot be made in one step. If two columns swap their names, "
                   "rename one of them to something else first."),
                {}, built.error().message);
            return false;
        }
        statements = built.value();
    }
    if (statements.isEmpty()) {
        setError(tr("There are no changes to apply."));
        return false;
    }
    for (const ColumnDef &c : m_before.columns)
        if (!change.originalColumns.contains(c.name))
            m_droppedColumns << c.name;
    m_statements = statements;
    m_reviewedParts
        = change.newName.isEmpty() ? change.table.parts : tablePath(change.newName).parts;
    emit reviewChanged();
    return true;
}

void TableEditorController::edit()
{
    setError({});
    m_statements.clear();
    m_droppedColumns.clear();
    emit reviewChanged();
}

bool TableEditorController::apply(const QString &typedName)
{
    if (m_state != State::Ready || m_statements.isEmpty())
        return false;
    // Read again: the connection may have been marked as production since the form was opened.
    const auto profile = m_connections != nullptr
        ? m_connections->model()->profile(QUuid::fromString(m_connectionId))
        : std::nullopt;
    Session *session = profile ? m_connections->tree()->metadataSession(m_connectionId) : nullptr;
    if (!profile || session == nullptr) {
        setError(tr("The connection is not open. Open it in the tree, then try again."));
        return false;
    }
    if (profile->production != m_production || profile->name != m_connectionName) {
        m_production = profile->production;
        m_connectionName = profile->name;
        emit stateChanged();
    }
    if (m_production && typedName != m_connectionName) {
        setError(tr("Type the name of the connection to change a production database."));
        return false;
    }
    std::vector<PlannedStatement> plan;
    for (const QString &sql : std::as_const(m_statements)) {
        PlannedStatement planned;
        planned.statement.sql = sql;
        planned.expectOneRow = false;
        plan.push_back(std::move(planned));
    }
    setError({});
    attach(session);
    setState(State::Applying);
    session->applyChanges(std::move(plan));
    return true;
}

void TableEditorController::cancel()
{
    if (m_state == State::Applying && m_session != nullptr)
        m_session->cancel();
}

void TableEditorController::onApplied()
{
    if (m_state != State::Applying)
        return;
    detach();
    const QString connectionId = m_connectionId;
    const QStringList parts = m_reviewedParts;
    const QStringList before = creating() ? QStringList() : tablePath(m_table).parts;
    const QStringList scope = m_scope;
    setState(State::Idle);
    close();
    if (m_connections != nullptr)
        m_connections->tree()->refreshTables(connectionId, scope,
                                             parts == before ? parts : QStringList());
    emit applied(connectionId, parts, before);
}

void TableEditorController::onApplyFailed(int statement, const Error &error)
{
    if (m_state != State::Applying)
        return;
    detach();
    QString hint;
    if (error.kind == ErrorKind::Connection)
        hint
            = tr("The connection was lost, so the change may or may not have been saved. Check the "
                 "table before trying again.");
    else if (statement >= 0 && error.kind != ErrorKind::Cancelled)
        hint = tr("Statement %1 failed. Everything was rolled back: nothing was changed.")
                   .arg(statement + 1);
    else
        hint = tr("Nothing was changed.");
    setError(error.kind == ErrorKind::Cancelled ? tr("The change was stopped.") : error.message,
             hint, error.detail);
    setState(State::Ready);
    emit applyFailed();
}

} // namespace quarry::ui
