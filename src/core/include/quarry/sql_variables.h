#pragma once

#include <QHash>
#include <QList>
#include <QString>
#include <QStringList>
#include <QStringView>
#include <QVariant>
#include <QVariantList>

namespace quarry {

class ISqlDialect;

// One `:name` or `${name}` found in a statement. [begin, end) covers the whole marker.
struct SqlVariableRef
{
    QString name;
    qsizetype begin = 0;
    qsizetype end = 0;
    bool braced = false; // ${name}
};

// A statement with its variables resolved. `parameters` is empty in Literals mode.
struct ResolvedSql
{
    QString sql;
    QVariantList parameters;
    QStringList missing; // variables without a value; sql is left untouched when not empty
};

// Script variables (H26). Markers inside strings, comments, quoted identifiers and dollar-quoted
// bodies are never touched, and neither is the PostgreSQL cast `::type`. SqlSafety, the history and
// the dialect must receive/store the right text: check the *resolved* statement, store the
// *original* one.
class SqlVariables
{
public:
    // Every marker, in order of appearance (a name used twice appears twice).
    // `mysql` reads the text with MySQL's rules (`\'` inside strings, `#` comments); without it the
    // marker in 'it\'s :x' would be taken for a variable.
    static QList<SqlVariableRef> find(QStringView statement, bool mysql = false);
    // Distinct names in order of first appearance (what the values dialog asks for).
    static QStringList names(QStringView statement, bool mysql = false);

    // useParameters: each marker becomes dialect.placeholder(n) and its value goes to `parameters`
    // (one entry per marker, in order). Otherwise the value is written into the text through
    // dialect.quoteLiteral() (numbers, booleans and NULL unquoted). A null QVariant is NULL.
    // A statement that already has native `?`/`$n` markers is always resolved with literals (the
    // numbering would clash). Negative numbers are written as `(-5)`.
    // shortcut: booleans are TRUE/FALSE, which T-SQL lacks; use parameters there, until the
    // dialect gets a boolean literal hook.
    static ResolvedSql resolve(QStringView statement, const QHash<QString, QVariant> &values,
                               const ISqlDialect &dialect, bool useParameters, bool mysql = false);
};

} // namespace quarry
