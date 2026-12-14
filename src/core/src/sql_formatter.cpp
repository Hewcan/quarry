#include "sql_lexer.h"

#include <quarry/sql_formatter.h>

#include <QLatin1StringView>

#include <algorithm>
#include <vector>

namespace quarry {
namespace {

using Kind = SqlLexer::Kind;

struct Tok
{
    Kind kind = Kind::End;
    QStringView text;
    bool gap = false; // whitespace right before it in the input
    bool newline = false; // ... and that whitespace holds a line break
};

enum class Clause { None, Select, From, Where, Join, Group, Set, Values, With, Other };

struct Frame
{
    bool sub = true; // a query level (base, or "(SELECT ..."): clauses break lines in it
    int indent = 0; // indent of its clause keywords
    int count = 0; // tokens seen (comments excluded)
    Clause clause = Clause::None;
    bool between = false;
    int caseDepth = 0;
};

bool isWord(const Tok &t, QLatin1StringView w)
{
    return t.kind == Kind::Word && t.text.compare(w, Qt::CaseInsensitive) == 0;
}

bool isOther(const Tok &t, QChar c)
{
    return t.kind == Kind::Other && t.text.size() == 1 && t.text[0] == c;
}

bool isJoinModifier(const Tok &t)
{
    return isWord(t, QLatin1StringView("INNER")) || isWord(t, QLatin1StringView("LEFT"))
        || isWord(t, QLatin1StringView("RIGHT")) || isWord(t, QLatin1StringView("FULL"))
        || isWord(t, QLatin1StringView("CROSS")) || isWord(t, QLatin1StringView("NATURAL"))
        || isWord(t, QLatin1StringView("OUTER"));
}

std::vector<Tok> tokenize(QStringView sql)
{
    std::vector<Tok> toks;
    SqlLexer lexer(sql, true);
    qsizetype prevEnd = 0;
    for (SqlLexer::Token t = lexer.next(); t.kind != Kind::End; t = lexer.next()) {
        const qsizetype start = t.text.data() - sql.data();
        Tok tok;
        tok.kind = t.kind;
        tok.text = t.text;
        const QStringView gap = sql.mid(prevEnd, start - prevEnd);
        tok.gap = !gap.isEmpty();
        tok.newline = gap.contains(u'\n') || gap.contains(u'\r');
        toks.push_back(tok);
        prevEnd = start + t.text.size();
    }
    return toks;
}

class Formatter
{
public:
    Formatter(QStringView sql, const SqlFormatOptions &options)
        : m_toks(tokenize(sql))
        , m_width(std::max(0, options.indentWidth))
    {
        m_frames.push_back(Frame {});
    }

    QString run()
    {
        for (m_i = 0; m_i < m_toks.size(); ++m_i) {
            const Tok &t = m_toks[m_i];
            if (t.kind == Kind::Comment) {
                comment(t);
            } else {
                token(t);
            }
        }
        return m_out;
    }

private:
    struct Pending
    {
        int newlines = 0; // 0: none, 1: a line break, 2: a blank line
        int indent = 0;
    };

    Frame &top() { return m_frames.back(); }

    void breakTo(int indent, int newlines = 1)
    {
        if (m_pending.newlines <= newlines) {
            m_pending.newlines = newlines;
        }
        m_pending.indent = indent;
    }

    void flushBreak()
    {
        m_out += u'\n';
        if (m_pending.newlines > 1) {
            m_out += u'\n';
        }
        m_out += QString(m_pending.indent * m_width, u' ');
        m_lineIndent = m_pending.indent;
        m_pending = {};
    }

    // Where a line that continues the current item goes (a statement's first line has none).
    int contIndent() { return top().count == 0 ? top().indent : top().indent + 1; }

    void comment(const Tok &t)
    {
        const bool lineComment = t.text.startsWith(QLatin1StringView("--"));
        if (m_out.isEmpty()) {
            m_out += t.text;
        } else if (t.newline) {
            if (m_pending.newlines == 0) {
                breakTo(contIndent());
            }
            const Pending keep = m_pending;
            flushBreak();
            m_out += t.text;
            m_pending = keep; // the next token still starts its own line
        } else {
            if (t.gap || m_afterComma) {
                m_out += u' ';
            }
            m_out += t.text;
        }
        m_afterComma = false;
        m_afterOpen = false;
        if (lineComment && m_pending.newlines == 0) {
            breakTo(contIndent());
        }
    }

    // The next token that is not a comment, or nullptr.
    const Tok *peek() const
    {
        for (size_t j = m_i + 1; j < m_toks.size(); ++j) {
            if (m_toks[j].kind != Kind::Comment) {
                return &m_toks[j];
            }
        }
        return nullptr;
    }

    bool startsClause(const Tok &t, const Tok *prev, const Tok *next, Clause &clause) const
    {
        if (t.kind != Kind::Word) {
            return false;
        }
        const auto w = [&](const char *s) { return isWord(t, QLatin1StringView(s)); };
        const auto prevIs
            = [&](const char *s) { return prev && isWord(*prev, QLatin1StringView(s)); };
        if (w("SELECT")) {
            clause = Clause::Select;
        } else if (w("FROM")) {
            if (prevIs("DELETE") || prevIs("DISTINCT")) {
                return false;
            }
            clause = Clause::From;
        } else if (w("WHERE")) {
            clause = Clause::Where;
        } else if (w("HAVING")) {
            clause = Clause::Where;
        } else if (w("GROUP") || w("ORDER")) {
            clause = Clause::Group;
        } else if (w("LIMIT") || w("OFFSET") || w("RETURNING") || w("UNION") || w("INTERSECT")
                   || w("EXCEPT") || w("FETCH") || w("WINDOW")) {
            clause = Clause::Other;
        } else if (w("VALUES")) {
            clause = Clause::Values;
        } else if (w("SET")) {
            clause = Clause::Set;
        } else if (w("INSERT") || w("UPDATE") || w("DELETE")) {
            // Only after a CTE; at the start of a statement there is nothing to break from,
            // and elsewhere they are part of ON DELETE, FOR UPDATE, AFTER INSERT...
            if (!prev || prev->kind != Kind::Close) {
                return false;
            }
            clause = Clause::Other;
        } else if (w("JOIN")) {
            if (prev && isJoinModifier(*prev)) {
                return false;
            }
            clause = Clause::Join;
        } else if (w("INNER") || w("LEFT") || w("RIGHT") || w("FULL") || w("CROSS")
                   || w("NATURAL")) {
            if ((prev && isJoinModifier(*prev)) || (next && next->kind == Kind::Open)) {
                return false; // left(x, 2)
            }
            clause = Clause::Join;
        } else {
            return false;
        }
        return true;
    }

    void token(const Tok &t)
    {
        Frame &f = top();
        const Tok *prev = m_prevIdx >= 0 ? &m_toks[size_t(m_prevIdx)] : nullptr;
        const Tok *next = peek();

        // Line breaks decided by this token itself.
        Clause clause = Clause::None;
        if (t.kind == Kind::Close && m_frames.size() > 1 && f.sub && f.count > 0) {
            breakTo(f.indent - 1);
        } else if (f.sub && f.count > 0 && startsClause(t, prev, next, clause)) {
            breakTo(f.indent);
        } else if (f.sub && f.caseDepth == 0 && f.count > 0
                   && (f.clause == Clause::Where || f.clause == Clause::Join)
                   && (isWord(t, QLatin1StringView("AND")) || isWord(t, QLatin1StringView("OR")))) {
            if (f.between && isWord(t, QLatin1StringView("AND"))) {
                f.between = false;
            } else {
                breakTo(f.indent + 1);
            }
        } else if (isWord(t, QLatin1StringView("AND")) && f.between) {
            f.between = false;
        }
        if (clause != Clause::None) {
            f.clause = clause;
            f.between = false;
        } else if (f.count == 0 && f.sub && t.kind == Kind::Word) {
            // First word of a statement or subquery that is not a starter keeps clause None
            // unless it is one (SELECT after "(" arrives through startsClause below).
            Clause first = Clause::None;
            if (startsClause(t, nullptr, next, first)) {
                f.clause = first;
            } else if (isWord(t, QLatin1StringView("WITH"))) {
                f.clause = Clause::With;
            }
        }
        if (isWord(t, QLatin1StringView("BETWEEN"))) {
            f.between = true;
        } else if (isWord(t, QLatin1StringView("CASE"))) {
            ++f.caseDepth;
        } else if (isWord(t, QLatin1StringView("END")) && f.caseDepth > 0) {
            --f.caseDepth;
        }

        // Separator before the token.
        if (!m_out.isEmpty()) {
            if (m_pending.newlines > 0) {
                flushBreak();
            } else {
                const bool noSpace
                    = t.kind == Kind::Close || isOther(t, u',') || isOther(t, u';') || m_afterOpen;
                if (!noSpace && (t.gap || m_afterComma)) {
                    m_out += u' ';
                }
            }
        }
        m_out += t.text;
        m_afterComma = false;
        m_afterOpen = false;
        m_prevIdx = qsizetype(m_i);
        ++f.count;

        // State after the token.
        if (t.kind == Kind::Open) {
            Frame inner;
            inner.sub = next
                && (isWord(*next, QLatin1StringView("SELECT"))
                    || isWord(*next, QLatin1StringView("WITH"))
                    || isWord(*next, QLatin1StringView("VALUES")));
            inner.indent = m_lineIndent + 1;
            m_frames.push_back(inner);
            if (inner.sub) {
                breakTo(inner.indent);
            } else {
                m_afterOpen = true;
            }
        } else if (t.kind == Kind::Close) {
            if (m_frames.size() > 1) {
                m_frames.pop_back();
            }
        } else if (isOther(t, u',')) {
            m_afterComma = true;
            Frame &cur = top();
            if (cur.sub && cur.count > 0
                && (cur.clause == Clause::Select || cur.clause == Clause::From
                    || cur.clause == Clause::Set || cur.clause == Clause::Values
                    || cur.clause == Clause::With)) {
                breakTo(cur.indent + 1);
            }
        } else if (isOther(t, u';')) {
            m_frames.resize(1);
            m_frames[0] = Frame {};
            breakTo(0, 2);
        }
    }

    std::vector<Tok> m_toks;
    int m_width = 4;
    std::vector<Frame> m_frames;
    Pending m_pending;
    QString m_out;
    size_t m_i = 0;
    qsizetype m_prevIdx = -1;
    int m_lineIndent = 0;
    bool m_afterComma = false;
    bool m_afterOpen = false;
};

} // namespace

QString formatSql(QStringView sql, const SqlFormatOptions &options)
{
    return Formatter(sql, options).run();
}

} // namespace quarry
