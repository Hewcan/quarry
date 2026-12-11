#include "toml_parser.h"

#include <QCoreApplication>
#include <QSet>
#include <QVariantList>

namespace quarry::ui {

namespace {

QString tr(const char *text)
{
    return QCoreApplication::translate("TomlParser", text);
}

struct Failure
{
    QString message;
};

class Parser
{
public:
    explicit Parser(const QString &text)
        : m_text(text)
    { }

    TomlResult run()
    {
        TomlResult result;
        try {
            parseAll();
            result.table = m_root;
        } catch (const Failure &f) {
            result.errorLine = m_line;
            result.error = f.message;
        }
        return result;
    }

private:
    [[noreturn]] static void fail(const QString &message) { throw Failure { message }; }

    bool atEnd() const { return m_pos >= m_text.size(); }
    QChar peek() const { return atEnd() ? QChar() : m_text.at(m_pos); }

    void skipBlanks()
    {
        while (!atEnd() && (peek() == QLatin1Char(' ') || peek() == QLatin1Char('\t')))
            ++m_pos;
    }
    void skipComment()
    {
        if (peek() == QLatin1Char('#'))
            while (!atEnd() && peek() != QLatin1Char('\n'))
                ++m_pos;
    }
    // Spaces, comments and line ends; used inside arrays.
    void skipSpace()
    {
        for (;;) {
            skipBlanks();
            skipComment();
            if (peek() == QLatin1Char('\r'))
                ++m_pos;
            if (peek() == QLatin1Char('\n')) {
                ++m_pos;
                ++m_line;
                continue;
            }
            return;
        }
    }
    void endOfLine()
    {
        skipBlanks();
        skipComment();
        if (peek() == QLatin1Char('\r'))
            ++m_pos;
        if (atEnd())
            return;
        if (peek() != QLatin1Char('\n'))
            fail(tr("Unexpected text after the value."));
        ++m_pos;
        ++m_line;
    }

    static bool isBare(QChar c)
    {
        return (c.unicode() < 128 && c.isLetterOrNumber()) || c == QLatin1Char('_')
            || c == QLatin1Char('-');
    }

    QString parseKey()
    {
        skipBlanks();
        if (peek() == QLatin1Char('"') || peek() == QLatin1Char('\''))
            return parseString();
        const int start = m_pos;
        while (!atEnd() && isBare(peek()))
            ++m_pos;
        if (start == m_pos)
            fail(tr("A name was expected here."));
        return m_text.mid(start, m_pos - start);
    }

    QString parseString()
    {
        const QChar quote = peek();
        ++m_pos;
        if (m_text.mid(m_pos, 2) == QString(2, quote))
            fail(tr("Multi-line strings are not supported."));
        QString out;
        for (;;) {
            if (atEnd() || peek() == QLatin1Char('\n'))
                fail(tr("The string is not closed."));
            const QChar c = peek();
            ++m_pos;
            if (c == quote)
                return out;
            if (c != QLatin1Char('\\') || quote == QLatin1Char('\'')) {
                out += c;
                continue;
            }
            const QChar e = peek();
            ++m_pos;
            switch (e.unicode()) {
            case 'n':
                out += QLatin1Char('\n');
                break;
            case 't':
                out += QLatin1Char('\t');
                break;
            case 'r':
                out += QLatin1Char('\r');
                break;
            case '"':
                out += QLatin1Char('"');
                break;
            case '\\':
                out += QLatin1Char('\\');
                break;
            default:
                fail(tr("Unknown escape sequence in the string."));
            }
        }
    }

    QVariant parseValue()
    {
        skipBlanks();
        const QChar c = peek();
        if (c == QLatin1Char('"') || c == QLatin1Char('\''))
            return parseString();
        if (c == QLatin1Char('['))
            return parseArray();
        if (c == QLatin1Char('{'))
            fail(tr("Inline tables are not supported; use a [table] section."));
        const int start = m_pos;
        while (!atEnd() && !QStringView(u" \t\r\n#,]").contains(peek()))
            ++m_pos;
        const QString word = m_text.mid(start, m_pos - start);
        if (word.isEmpty())
            fail(tr("A value was expected here."));
        if (word == QLatin1String("true"))
            return true;
        if (word == QLatin1String("false"))
            return false;
        QString num = word;
        num.remove(QLatin1Char('_'));
        bool ok = false;
        const qlonglong i = num.toLongLong(&ok, 10);
        if (ok)
            return i;
        // toDouble accepts "nan" and "inf"; layouts have no use for them.
        const bool numeric = !num.isEmpty()
            && (num.at(0).isDigit() || num.at(0) == QLatin1Char('-')
                || num.at(0) == QLatin1Char('+') || num.at(0) == QLatin1Char('.'));
        const double d = num.toDouble(&ok);
        if (ok && numeric && !num.contains(QLatin1Char('n')) && !num.contains(QLatin1Char('N')))
            return d;
        fail(tr("\"%1\" is not a valid value. Text must be in quotes.").arg(word));
    }

    QVariant parseArray()
    {
        ++m_pos; // [
        QVariantList list;
        for (;;) {
            skipSpace();
            if (atEnd())
                fail(tr("The array is not closed."));
            if (peek() == QLatin1Char(']')) {
                ++m_pos;
                return list;
            }
            list << parseValue();
            skipSpace();
            if (peek() == QLatin1Char(',')) {
                ++m_pos;
                continue;
            }
            if (peek() != QLatin1Char(']'))
                fail(tr("A comma or ] was expected in the array."));
        }
    }

    // Returns `map` with `value` stored at path/key. QVariantMap has value semantics, so the
    // path is rebuilt on the way back. shortcut: a copy per key; layouts are a few dozen keys,
    // switch to a node tree if they grow.
    static QVariantMap store(QVariantMap map, const QStringList &path, int depth,
                             const QString &key, const QVariant &value, bool tableOnly)
    {
        if (depth == path.size()) {
            if (tableOnly)
                return map;
            if (map.contains(key))
                fail(tr("The key \"%1\" is defined twice.").arg(key));
            map.insert(key, value);
            return map;
        }
        const QString &part = path.at(depth);
        const QVariant sub = map.value(part);
        if (sub.isValid() && sub.typeId() != QMetaType::QVariantMap)
            fail(tr("\"%1\" is already a value, not a table.").arg(part));
        map.insert(part, store(sub.toMap(), path, depth + 1, key, value, tableOnly));
        return map;
    }

    void parseHeader()
    {
        ++m_pos; // [
        if (peek() == QLatin1Char('['))
            fail(tr("Arrays of tables are not supported."));
        m_path.clear();
        for (;;) {
            m_path << parseKey();
            skipBlanks();
            if (peek() == QLatin1Char('.')) {
                ++m_pos;
                continue;
            }
            break;
        }
        if (peek() != QLatin1Char(']'))
            fail(tr("The table name must end with ]."));
        ++m_pos;
        const QString joined = m_path.join(QLatin1Char('.'));
        if (m_declared.contains(joined))
            fail(tr("The table [%1] is defined twice.").arg(joined));
        m_declared.insert(joined);
        m_root = store(m_root, m_path, 0, QString(), QVariant(), true);
        endOfLine();
    }

    void parseAll()
    {
        if (m_text.startsWith(QChar(0xFEFF)))
            ++m_pos;
        while (!atEnd()) {
            skipBlanks();
            const QChar c = peek();
            if (c == QLatin1Char('#') || c == QLatin1Char('\r') || c == QLatin1Char('\n')
                || atEnd()) {
                endOfLine();
                continue;
            }
            if (c == QLatin1Char('[')) {
                parseHeader();
                continue;
            }
            const QString key = parseKey();
            skipBlanks();
            if (peek() == QLatin1Char('.'))
                fail(tr("Dotted keys are not supported; use a [table] section."));
            if (peek() != QLatin1Char('='))
                fail(tr("\"=\" was expected after the name \"%1\".").arg(key));
            ++m_pos;
            const QVariant value = parseValue();
            m_root = store(m_root, m_path, 0, key, value, false);
            endOfLine();
        }
    }

    QString m_text;
    int m_pos = 0;
    int m_line = 1;
    QVariantMap m_root;
    QStringList m_path;
    QSet<QString> m_declared;
};

} // namespace

TomlResult parseToml(const QString &text)
{
    return Parser(text).run();
}

} // namespace quarry::ui
