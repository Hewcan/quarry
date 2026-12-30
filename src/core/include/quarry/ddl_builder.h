#pragma once

#include <quarry/object_path.h>
#include <quarry/provider_api.h>
#include <quarry/result.h>

#include <QString>
#include <QStringList>

namespace quarry {

// The changes of one table for DdlBuilder::alterStatements(). `after` starts as a copy of `before`:
// an index or foreign key that is still there unchanged is not touched, any other is new. The
// names of the columns in `after`, also in what stays, are the ones of `after`. Whatever used a
// dropped column is new even if it is asked for with the same names.
struct TableChange
{
    ObjectPath table; // with its current name
    QString newName; // "" = not renamed
    TableDetails before;
    TableDetails after;
    QStringList originalColumns; // for each of after.columns, its name in `before`; "" = new
};

// The DDL shown in the "Structure" tab of a data tab (H11 phase 4, ARCHITECTURE §6.10). It is
// RECONSTRUCTED from what IConnection::describe gives (columns, primary key, indexes, foreign
// keys), not read from the server: CHECK constraints, triggers, collations, storage options and
// anything else `describe` does not carry are not in it, and the first line says so. It is for
// reading and copying, never for running on its own as a faithful copy of the table.
//
// It also writes the statements of the table editor (H31, ARCHITECTURE §6.16): createStatements()
// and alterStatements(), for the engines whose dialect declares tableDdl().
class DdlBuilder
{
public:
    // The first line of every result: "-- Reconstructed by Quarry from the table's structure. ..."
    // (see ddlHeader()). Then, for a table:
    //
    //   CREATE TABLE <qualified name> (
    //       <col> <nativeType> [NOT NULL] [DEFAULT <expression>],
    //       ...
    //       [CONSTRAINT <name>] PRIMARY KEY (<cols>),
    //       [CONSTRAINT <name>] FOREIGN KEY (<cols>) REFERENCES <qualified target> (<cols>)
    //   );
    //
    // followed by one `CREATE [UNIQUE] INDEX <name> ON <qualified name> (<cols>);` per index that
    // is not the primary key's own (an index whose columns equal the primary key and is unique is
    // taken to be it). Identifiers go through dialect.quoteIdentifier / qualifiedName; the native
    // type and the default expression are the provider's own text, written as they came. A column
    // without a native type is written with its ValueType name in upper case. For a view
    // (`isView`), instead of the CREATE TABLE: the header, a line "-- The definition of a view is
    // not available here." and the list of its columns as comments ("--   <col> <type>").
    // Every statement ends with ";" and each is separated by a blank line; lines use 4 spaces and
    // "\n" line ends. Deterministic: the same input always gives the same text.
    static QString build(const ISqlDialect &dialect, const ObjectPath &table,
                         const TableDetails &details, bool isView = false);
    // The warning line (translatable, in the context "quarry::DdlBuilder").
    static QString header();

    // CREATE TABLE, then one CREATE INDEX per index. One statement per item, without the final ";".
    static QStringList createStatements(const ISqlDialect &dialect, const ObjectPath &table,
                                        const TableDetails &details);
    // The ALTER TABLE, CREATE INDEX and DROP INDEX statements that turn `before` into `after`, in
    // an order that works; empty when nothing changes. Renaming the table goes last. Unsupported
    // when the engine cannot do one of the changes (TableDdl), or when two columns swap names.
    static Result<QStringList> alterStatements(const ISqlDialect &dialect,
                                               const TableChange &change);
};

} // namespace quarry
