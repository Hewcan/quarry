#include <quarry/ddl_builder.h>

#include <QCoreApplication>
#include <QStringList>

#include <algorithm>
#include <utility>
#include <vector>

namespace quarry {

namespace {

QString tr(const char *text)
{
    return QCoreApplication::translate("quarry::DdlBuilder", text);
}

// Stands in for a native type the provider did not report.
QString typeName(ValueType type)
{
    switch (type) {
    case ValueType::Null:
        return QStringLiteral("NULL");
    case ValueType::Bool:
        return QStringLiteral("BOOL");
    case ValueType::Int64:
        return QStringLiteral("INT64");
    case ValueType::Double:
        return QStringLiteral("DOUBLE");
    case ValueType::Decimal:
        return QStringLiteral("DECIMAL");
    case ValueType::Text:
        return QStringLiteral("TEXT");
    case ValueType::Bytes:
        return QStringLiteral("BYTES");
    case ValueType::Date:
        return QStringLiteral("DATE");
    case ValueType::Time:
        return QStringLiteral("TIME");
    case ValueType::DateTime:
        return QStringLiteral("DATETIME");
    case ValueType::DateTimeTz:
        return QStringLiteral("DATETIMETZ");
    case ValueType::Uuid:
        return QStringLiteral("UUID");
    case ValueType::Json:
        return QStringLiteral("JSON");
    case ValueType::Other:
        return QStringLiteral("OTHER");
    }
    return {};
}

QString columnType(const ColumnDef &column)
{
    return column.nativeType.isEmpty() ? typeName(column.type) : column.nativeType;
}

QString columnList(const ISqlDialect &dialect, const QStringList &columns)
{
    QStringList quoted;
    quoted.reserve(columns.size());
    for (const QString &c : columns)
        quoted << dialect.quoteIdentifier(c);
    return quoted.join(QStringLiteral(", "));
}

QString columnDefinition(const ISqlDialect &dialect, const ColumnDef &column)
{
    QString line = dialect.quoteIdentifier(column.name) + QLatin1Char(' ') + columnType(column);
    if (!column.nullable)
        line += QStringLiteral(" NOT NULL");
    if (!column.defaultExpression.isEmpty())
        line += QStringLiteral(" DEFAULT ") + column.defaultExpression;
    return line;
}

QString constraintPrefix(const ISqlDialect &dialect, const QString &name)
{
    return name.isEmpty()
        ? QString()
        : QStringLiteral("CONSTRAINT ") + dialect.quoteIdentifier(name) + QLatin1Char(' ');
}

QString foreignKeyClause(const ISqlDialect &dialect, const ForeignKeyDef &fk)
{
    const QStringList &target = fk.referencedTable.parts;
    QString line = constraintPrefix(dialect, fk.name) + QStringLiteral("FOREIGN KEY (")
        + columnList(dialect, fk.columns) + QStringLiteral(") REFERENCES ")
        + (dialect.tableDdl().localNames ? dialect.quoteIdentifier(target.value(target.size() - 1))
                                         : dialect.qualifiedName(fk.referencedTable));
    if (!fk.referencedColumns.isEmpty()) // none = the primary key of the target
        line += QStringLiteral(" (") + columnList(dialect, fk.referencedColumns) + QLatin1Char(')');
    return line;
}

QString createTable(const ISqlDialect &dialect, const ObjectPath &table,
                    const TableDetails &details)
{
    QStringList lines;
    lines.reserve(static_cast<qsizetype>(details.columns.size())
                  + static_cast<qsizetype>(details.foreignKeys.size()) + 1);
    for (const ColumnDef &c : details.columns)
        lines << columnDefinition(dialect, c);
    if (details.primaryKey && !details.primaryKey->isEmpty())
        lines << QStringLiteral("PRIMARY KEY (") + columnList(dialect, *details.primaryKey)
                + QLatin1Char(')');
    for (const ForeignKeyDef &fk : details.foreignKeys)
        lines << foreignKeyClause(dialect, fk);
    return QStringLiteral("CREATE TABLE ") + dialect.qualifiedName(table)
        + QStringLiteral(" (\n    ") + lines.join(QStringLiteral(",\n    "))
        + QStringLiteral("\n)");
}

// The name of an index of `table`, qualified like the table.
QString indexName(const ISqlDialect &dialect, const ObjectPath &table, const QString &name)
{
    return dialect.qualifiedName(ObjectPath {
        table.parts.mid(0, table.parts.size() - 1) + QStringList { name }, ObjectKind::Index });
}

QString createIndex(const ISqlDialect &dialect, const ObjectPath &table, const IndexDef &index)
{
    const bool local = dialect.tableDdl().localNames;
    return QStringLiteral("CREATE ") + (index.unique ? QStringLiteral("UNIQUE ") : QString())
        + QStringLiteral("INDEX ")
        + (local ? indexName(dialect, table, index.name) : dialect.quoteIdentifier(index.name))
        + QStringLiteral(" ON ")
        + (local ? dialect.quoteIdentifier(table.parts.value(table.parts.size() - 1))
                 : dialect.qualifiedName(table))
        + QStringLiteral(" (") + columnList(dialect, index.columns) + QLatin1Char(')');
}

bool sameIndex(const IndexDef &a, const IndexDef &b)
{
    return a.name == b.name && a.columns == b.columns && a.unique == b.unique
        && a.constraint == b.constraint;
}

bool sameForeignKey(const ForeignKeyDef &a, const ForeignKeyDef &b)
{
    return a.name == b.name && a.columns == b.columns
        && a.referencedTable.parts == b.referencedTable.parts
        && a.referencedColumns == b.referencedColumns;
}

// `names` (columns of the table before the change) as they are called after it. A dropped column
// matches nothing, not even a new one with the same name: what used it is gone with it.
QStringList afterNames(const TableChange &change, const QStringList &names)
{
    QStringList out;
    out.reserve(names.size());
    for (const QString &name : names) {
        const qsizetype at = change.originalColumns.indexOf(name);
        const bool column = std::ranges::find(change.before.columns, name, &ColumnDef::name)
            != change.before.columns.end();
        if (at >= 0)
            out << change.after.columns.at(static_cast<size_t>(at)).name;
        else
            out << (column ? QChar(u'\0') + name : name); // an expression stays as it is
    }
    return out;
}

// The items of `from` that are not in `in`.
template<typename T, typename Same>
std::vector<T> missing(const std::vector<T> &from, const std::vector<T> &in, Same same)
{
    std::vector<T> out;
    for (const T &item : from)
        if (std::ranges::none_of(in, [&](const T &other) { return same(item, other); }))
            out.push_back(item);
    return out;
}

Error unsupported(const QString &message)
{
    return Error { ErrorKind::Unsupported, message, {}, {}, {} };
}

} // namespace

QString DdlBuilder::header()
{
    return tr("-- Reconstructed by Quarry from the table's structure. CHECK constraints, triggers "
              "and engine options are not included.");
}

QString DdlBuilder::build(const ISqlDialect &dialect, const ObjectPath &table,
                          const TableDetails &details, bool isView)
{
    const QString nl = QStringLiteral("\n");
    QString out = header() + nl + nl;

    if (isView) {
        out += tr("-- The definition of a view is not available here.") + nl;
        for (const ColumnDef &c : details.columns)
            out += QStringLiteral("--   ") + c.name + QLatin1Char(' ') + columnType(c) + nl;
        return out;
    }
    if (details.columns.empty())
        return out + tr("-- No columns are known for this table.") + nl;

    out += createTable(dialect, table, details) + QStringLiteral(";") + nl;
    for (const IndexDef &index : details.indexes) {
        if (index.unique && details.primaryKey && index.columns == *details.primaryKey)
            continue;
        out += nl + createIndex(dialect, table, index) + QStringLiteral(";") + nl;
    }
    return out;
}

QStringList DdlBuilder::createStatements(const ISqlDialect &dialect, const ObjectPath &table,
                                         const TableDetails &details)
{
    QStringList out { createTable(dialect, table, details) };
    for (const IndexDef &index : details.indexes)
        out << createIndex(dialect, table, index);
    return out;
}

Result<QStringList> DdlBuilder::alterStatements(const ISqlDialect &dialect,
                                                const TableChange &change)
{
    const TableDdl can = dialect.tableDdl();
    const TableDetails &before = change.before;
    const TableDetails &after = change.after;
    const QString alter
        = QStringLiteral("ALTER TABLE ") + dialect.qualifiedName(change.table) + QLatin1Char(' ');
    const auto dropConstraint = [&](const QString &name) {
        return alter + QStringLiteral("DROP CONSTRAINT ") + dialect.quoteIdentifier(name);
    };
    const auto originalOf
        = [&](size_t i) { return change.originalColumns.value(static_cast<qsizetype>(i)); };

    // What the table has now, seen with the new column names: what is equal to that in `after`
    // stays, the rest goes or comes. The names to drop are the same ones.
    std::vector<IndexDef> currentIndexes = before.indexes;
    for (IndexDef &index : currentIndexes) {
        index.columns = afterNames(change, index.columns);
        for (const QString &name : std::as_const(index.dependsOn))
            if (!change.originalColumns.contains(name))
                index.columns << QChar(u'\0') + name;
    }
    std::vector<ForeignKeyDef> currentKeys = before.foreignKeys;
    for (ForeignKeyDef &fk : currentKeys) {
        fk.columns = afterNames(change, fk.columns);
        if (fk.referencedTable.parts == change.table.parts)
            fk.referencedColumns = afterNames(change, fk.referencedColumns);
    }
    const auto droppedKeys = missing(currentKeys, after.foreignKeys, sameForeignKey);
    const auto addedKeys = missing(after.foreignKeys, currentKeys, sameForeignKey);
    const auto droppedIndexes = missing(currentIndexes, after.indexes, sameIndex);
    // The key the table has now, with the new names of its columns ("" = the column goes).
    QStringList currentKey;
    for (const QString &name : before.primaryKey.value_or(QStringList())) {
        const qsizetype at = change.originalColumns.indexOf(name);
        currentKey << (at < 0 ? QString() : after.columns.at(static_cast<size_t>(at)).name);
    }
    const QStringList newKey = after.primaryKey.value_or(QStringList());
    const bool keyChanges = currentKey != newKey;
    if (!can.alterConstraints
        && (keyChanges || !droppedKeys.empty() || !addedKeys.empty()
            || std::ranges::any_of(droppedIndexes, &IndexDef::constraint)))
        return fail(unsupported(tr("This engine cannot change the keys or constraints of a table "
                                   "that already exists.")));

    // Constraints and indexes that go, before the columns they use. Foreign keys first: one from
    // the table to itself may need one of its indexes.
    QStringList out;
    for (const ForeignKeyDef &fk : droppedKeys)
        out << dropConstraint(fk.name);
    for (const IndexDef &index : droppedIndexes)
        out << (index.constraint
                    ? dropConstraint(index.name)
                    : QStringLiteral("DROP INDEX ") + indexName(dialect, change.table, index.name));
    if (keyChanges && !currentKey.isEmpty())
        out << dropConstraint(before.primaryKeyName);

    QStringList names; // the columns the table has at each point
    for (const ColumnDef &c : before.columns) {
        if (change.originalColumns.contains(c.name))
            names << c.name;
        else
            out << alter + QStringLiteral("DROP COLUMN ") + dialect.quoteIdentifier(c.name);
    }

    // a -> b, b -> c has to start with the second: a name is taken only once it is free.
    std::vector<std::pair<QString, QString>> renames;
    for (size_t i = 0; i < after.columns.size(); ++i)
        if (const QString from = originalOf(i); !from.isEmpty() && from != after.columns[i].name)
            renames.emplace_back(from, after.columns[i].name);
    while (!renames.empty()) {
        const auto next = std::ranges::find_if(
            renames, [&](const auto &rename) { return !names.contains(rename.second); });
        if (next == renames.end())
            return fail(unsupported(tr("Two columns cannot swap their names in one step. Rename "
                                       "one of them to something else first.")));
        out << alter + QStringLiteral("RENAME COLUMN ") + dialect.quoteIdentifier(next->first)
                + QStringLiteral(" TO ") + dialect.quoteIdentifier(next->second);
        names.replace(names.indexOf(next->first), next->second);
        renames.erase(next);
    }

    QStringList added; // new columns go after the changes to the ones that stay
    for (size_t i = 0; i < after.columns.size(); ++i) {
        const ColumnDef &c = after.columns[i];
        const QString original = originalOf(i);
        if (original.isEmpty()) {
            added << alter + QStringLiteral("ADD COLUMN ") + columnDefinition(dialect, c);
            continue;
        }
        const auto old = std::ranges::find(before.columns, original, &ColumnDef::name);
        if (old == before.columns.end())
            return fail(Error { ErrorKind::Internal,
                                tr("The column \"%1\" is not in the table.").arg(original),
                                {},
                                {},
                                {} });
        const bool type = c.nativeType != old->nativeType;
        const bool nullable = c.nullable != old->nullable;
        const bool byDefault = c.defaultExpression != old->defaultExpression;
        if ((type || nullable || byDefault) && !can.alterColumns)
            return fail(unsupported(tr("This engine cannot change the type, NOT NULL or the "
                                       "default value of a column that already exists: \"%1\".")
                                        .arg(c.name)));
        const QString column = alter + QStringLiteral("ALTER COLUMN ")
            + dialect.quoteIdentifier(c.name) + QLatin1Char(' ');
        // The old default may not convert to the new type: it goes first.
        if (byDefault && !old->defaultExpression.isEmpty()
            && (type || c.defaultExpression.isEmpty()))
            out << column + QStringLiteral("DROP DEFAULT");
        if (type)
            out << column + QStringLiteral("TYPE ") + columnType(c);
        if (byDefault && !c.defaultExpression.isEmpty())
            out << column + QStringLiteral("SET DEFAULT ") + c.defaultExpression;
        if (nullable)
            out << column
                    + (c.nullable ? QStringLiteral("DROP NOT NULL")
                                  : QStringLiteral("SET NOT NULL"));
    }
    out << added;

    if (keyChanges && !newKey.isEmpty())
        out << alter + QStringLiteral("ADD ") + constraintPrefix(dialect, before.primaryKeyName)
                + QStringLiteral("PRIMARY KEY (") + columnList(dialect, newKey) + QLatin1Char(')');
    for (const IndexDef &index : missing(after.indexes, currentIndexes, sameIndex))
        out << createIndex(dialect, change.table, index);
    for (const ForeignKeyDef &fk : addedKeys)
        out << alter + QStringLiteral("ADD ") + foreignKeyClause(dialect, fk);
    if (!change.newName.isEmpty()
        && change.newName != change.table.parts.value(change.table.parts.size() - 1))
        out << alter + QStringLiteral("RENAME TO ") + dialect.quoteIdentifier(change.newName);
    return out;
}

} // namespace quarry
