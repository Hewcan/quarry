#pragma once

#include <QStringView>

namespace quarry {

// Generic (not dialect-specific) SQL tokenizer: just enough to find words and parenthesis depth
// while skipping comments, strings, quoted identifiers and dollar-quoted bodies. Tokens are views
// into the original text; nothing is copied.
class SqlLexer
{
public:
    enum class Kind { End, Word, Open, Close, Other, Comment };

    struct Token
    {
        Kind kind = Kind::End;
        QStringView text;
    };

    // keepComments: comments come back as Kind::Comment tokens instead of being skipped (the
    // formatter must not lose them). Everyone else leaves it off.
    // mysql: a backslash escapes inside '...' and "...", and `#` starts a line comment.
    explicit SqlLexer(QStringView text, bool keepComments = false, bool mysql = false)
        : m_text(text)
        , m_keepComments(keepComments)
        , m_mysql(mysql)
    { }

    Token next();

private:
    qsizetype skipBlockComment(qsizetype i) const;
    qsizetype skipQuoted(qsizetype i, QChar close, bool backslash) const;
    qsizetype dollarQuoteEnd(qsizetype i) const;

    QStringView m_text;
    qsizetype m_pos = 0;
    bool m_keepComments = false;
    bool m_mysql = false;
};

} // namespace quarry
