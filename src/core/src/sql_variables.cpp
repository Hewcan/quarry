#include "sql_lexer.h"

#include <quarry/provider_api.h>
#include <quarry/sql_variables.h>

#include <QMetaType>

#include <cmath>
#include <vector>

namespace quarry {
namespace {

bool isNameStart(QChar c)
{
    return c.isLetter() || c == u'_';
}

bool isNamePart(QChar c)
{
    return c.isLetterOrNumber() || c == u'_';
}

QString literalFor(const QVariant &v, const ISqlDialect &dialect)
{
    if (!v.isValid() || v.isNull())
        return QStringLiteral("NULL");
    switch (v.typeId()) {
    case QMetaType::Bool:
        return v.toBool() ? QStringLiteral("TRUE") : QStringLiteral("FALSE");
    case QMetaType::Short:
    case QMetaType::UShort:
    case QMetaType::Int:
    case QMetaType::UInt:
    case QMetaType::Long:
    case QMetaType::ULong:
    case QMetaType::LongLong:
    case QMetaType::ULongLong:
    case QMetaType::Float:
    case QMetaType::Double: {
        const double d = v.toDouble();
        if (!std::isfinite(d))
            return dialect.quoteLiteral(v.toString()); // NaN/Inf have no numeric literal
        const QString s = v.toString();
        // Parentheses: `b-:x` with x = -5 must not become `b--5`, a line comment.
        return s.startsWith(u'-') ? u'(' + s + u')' : s;
    }
    default:
        return dialect.quoteLiteral(v.toString());
    }
}

// A native `?` or `$n` marker outside strings and comments.
bool hasNativeMarkers(QStringView text, bool mysql)
{
    SqlLexer lexer(text, false, mysql);
    for (SqlLexer::Token t = lexer.next(); t.kind != SqlLexer::Kind::End; t = lexer.next()) {
        if (t.kind != SqlLexer::Kind::Other || t.text.size() != 1)
            continue;
        if (t.text[0] == u'?')
            return true;
        if (t.text[0] == u'$') {
            const qsizetype end = t.text.data() - text.data() + 1;
            if (end < text.size() && text[end].isDigit())
                return true;
        }
    }
    return false;
}

// `${name}` starting at the `$` at `at`; false when it is not one.
bool parseBraced(QStringView text, qsizetype at, SqlVariableRef &out)
{
    if (at + 2 >= text.size() || text[at] != u'$' || text[at + 1] != u'{'
        || !isNameStart(text[at + 2]))
        return false;
    qsizetype e = at + 2;
    while (e < text.size() && isNamePart(text[e]))
        ++e;
    if (e >= text.size() || text[e] != u'}')
        return false;
    out = { text.mid(at + 2, e - at - 2).toString(), at, e + 1, true };
    return true;
}

} // namespace

QList<SqlVariableRef> SqlVariables::find(QStringView text, bool mysql)
{
    struct Tok
    {
        qsizetype begin;
        qsizetype end;
        SqlLexer::Kind kind;
    };
    std::vector<Tok> toks;
    SqlLexer lexer(text, false, mysql);
    for (SqlLexer::Token t = lexer.next(); t.kind != SqlLexer::Kind::End; t = lexer.next()) {
        const qsizetype b = t.text.data() - text.data();
        toks.push_back({ b, b + t.text.size(), t.kind });
    }

    QList<SqlVariableRef> out;
    for (size_t i = 0; i < toks.size(); ++i) {
        const Tok &t = toks[i];
        if (t.kind != SqlLexer::Kind::Other || t.end - t.begin != 1)
            continue; // words, parentheses, strings and quoted names are never a marker
        const QChar c = text[t.begin];
        if (c == u':') {
            // `::` cast, or glued to a word/number (`a:b`, `12:30`): not a variable.
            if (t.begin > 0 && (isNamePart(text[t.begin - 1]) || text[t.begin - 1] == u':'))
                continue;
            if (i + 1 >= toks.size())
                continue;
            const Tok &n = toks[i + 1];
            if (n.kind != SqlLexer::Kind::Word || n.begin != t.end || !isNameStart(text[n.begin]))
                continue;
            qsizetype e = n.begin;
            while (e < text.size() && isNamePart(text[e]))
                ++e;
            out.append({ text.mid(n.begin, e - n.begin).toString(), t.begin, e, false });
            ++i;
            // The lexer word also takes `$`: `:a${b}` leaves the `${b}` inside it.
            SqlVariableRef braced;
            if (e < n.end && parseBraced(text, e, braced)) {
                out.append(braced);
                while (i + 1 < toks.size() && toks[i + 1].begin < braced.end)
                    ++i;
            }
        } else if (c == u'$') {
            SqlVariableRef braced;
            if (!parseBraced(text, t.begin, braced))
                continue;
            out.append(braced);
            while (i + 1 < toks.size() && toks[i + 1].begin < braced.end)
                ++i;
        }
    }
    return out;
}

QStringList SqlVariables::names(QStringView statement, bool mysql)
{
    QStringList out;
    for (const SqlVariableRef &r : find(statement, mysql)) {
        if (!out.contains(r.name))
            out.append(r.name);
    }
    return out;
}

ResolvedSql SqlVariables::resolve(QStringView statement, const QHash<QString, QVariant> &values,
                                  const ISqlDialect &dialect, bool useParameters, bool mysql)
{
    ResolvedSql out;
    const QList<SqlVariableRef> refs = find(statement, mysql);
    for (const SqlVariableRef &r : refs) {
        if (!values.contains(r.name) && !out.missing.contains(r.name))
            out.missing.append(r.name);
    }
    if (!out.missing.isEmpty()) {
        out.sql = statement.toString();
        return out;
    }
    // Mixing with native markers would misnumber/misalign the parameters: write literals instead.
    if (useParameters && hasNativeMarkers(statement, mysql))
        useParameters = false;
    qsizetype pos = 0;
    for (const SqlVariableRef &r : refs) {
        out.sql += statement.mid(pos, r.begin - pos);
        const QVariant v = values.value(r.name);
        if (useParameters) {
            out.parameters.append(v);
            out.sql += dialect.placeholder(static_cast<int>(out.parameters.size()));
        } else {
            out.sql += literalFor(v, dialect);
        }
        pos = r.end;
    }
    out.sql += statement.mid(pos);
    return out;
}

} // namespace quarry
