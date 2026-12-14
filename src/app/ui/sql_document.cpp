#include "sql_document.h"

#include <quarry/sql_formatter.h>
#include <quarry/text_search.h>

#include <QCoreApplication>
#include <QQuickTextDocument>
#include <QTextBlock>
#include <QTextCursor>
#include <QTextDocument>

#include <KSyntaxHighlighting/Definition>
#include <KSyntaxHighlighting/Format>
#include <KSyntaxHighlighting/Repository>
#include <KSyntaxHighlighting/SyntaxHighlighter>
#include <KSyntaxHighlighting/Theme>
#include <algorithm>
#include <memory>

namespace quarry::ui {

using namespace Qt::StringLiterals;

namespace {

// One Repository for the whole app, created by the first editor that needs it (never at
// startup: ARCHITECTURE section 12) and released before the application object goes away.
KSyntaxHighlighting::Repository &repository()
{
    static std::unique_ptr<KSyntaxHighlighting::Repository> repo;
    if (!repo) {
        repo = std::make_unique<KSyntaxHighlighting::Repository>();
        qAddPostRoutine([] { repo.reset(); });
    }
    return *repo;
}

KSyntaxHighlighting::Definition definitionNamed(const QString &name)
{
    auto &repo = repository();
    auto def = repo.definitionForName(name);
    return def.isValid() ? def : repo.definitionForName(QStringLiteral("SQL"));
}

} // namespace

// Colors from the Theme syntax tokens instead of a KSyntaxHighlighting theme file: the tokens
// are the single, contrast-tested source of colors, and a theme switch only repaints.
class SqlHighlighter : public KSyntaxHighlighting::SyntaxHighlighter
{
public:
    using KSyntaxHighlighting::SyntaxHighlighter::SyntaxHighlighter;

    void setThemeManager(ThemeManager *theme) { m_theme = theme; }

protected:
    void applyFormat(int offset, int length, const KSyntaxHighlighting::Format &format) override
    {
        if (!format.isValid() || m_theme == nullptr)
            return;
        using Style = KSyntaxHighlighting::Theme::TextStyle;
        Token token = Token::FgDefault;
        bool italic = false;
        switch (format.textStyle()) {
        case Style::Keyword:
        case Style::ControlFlow:
        case Style::Import:
        case Style::Preprocessor:
        case Style::Extension:
            token = Token::SynKeyword;
            break;
        case Style::Function:
        case Style::BuiltIn:
            token = Token::SynFunction;
            break;
        case Style::String:
        case Style::Char:
        case Style::SpecialChar:
        case Style::VerbatimString:
        case Style::SpecialString:
            token = Token::SynString;
            break;
        case Style::DecVal:
        case Style::BaseN:
        case Style::Float:
        case Style::Constant:
            token = Token::SynNumber;
            break;
        case Style::DataType:
            token = Token::SynType;
            break;
        case Style::Operator:
            token = Token::SynOperator;
            break;
        case Style::Comment:
        case Style::Documentation:
        case Style::Annotation:
        case Style::CommentVar:
        case Style::RegionMarker:
            token = Token::SynComment;
            italic = true; // comments differ from code by more than color
            break;
        case Style::Error:
        case Style::Alert:
            token = Token::Danger;
            break;
        default:
            return; // normal text keeps the editor's own color
        }
        QTextCharFormat out;
        out.setForeground(QColor::fromRgba(m_theme->token(token)));
        if (italic)
            out.setFontItalic(true);
        setFormat(offset, length, out);
    }

private:
    ThemeManager *m_theme = nullptr; // SqlDocument tells us when it goes away
};

SqlDocument::SqlDocument(QObject *parent)
    : QObject(parent)
{ }

SqlDocument::~SqlDocument()
{
    dropHighlighter(); // an editor that goes away must stop highlighting its document
}

void SqlDocument::dropHighlighter()
{
    if (auto *hl = static_cast<SqlHighlighter *>(m_highlighter)) {
        hl->disconnect(this);
        hl->setDocument(nullptr);
        hl->deleteLater();
    }
    m_highlighter = nullptr;
}

void SqlDocument::setTextDocument(QQuickTextDocument *document)
{
    if (document == m_quickDocument)
        return;
    if (m_quickDocument)
        m_quickDocument->disconnect(this);
    m_quickDocument = document;
    if (document)
        connect(document, &QObject::destroyed, this, [this] { m_quickDocument = nullptr; });
    attach(document != nullptr ? document->textDocument() : nullptr);
    emit textDocumentChanged();
}

void SqlDocument::attach(QTextDocument *document)
{
    if (document == m_document && (document == nullptr || m_highlighter != nullptr))
        return;
    dropHighlighter();
    if (m_document)
        m_document->disconnect(this);
    m_document = document;
    if (document == nullptr)
        return;
    connect(document, &QObject::destroyed, this, [this] { m_document = nullptr; });
    m_highlighter = new SqlHighlighter(document);
    connect(m_highlighter, &QObject::destroyed, this, [this] { m_highlighter = nullptr; });
    static_cast<SqlHighlighter *>(m_highlighter)->setThemeManager(m_theme);
    applyDefinition();
}

void SqlDocument::applyDefinition()
{
    auto *hl = static_cast<SqlHighlighter *>(m_highlighter);
    if (hl == nullptr)
        return;
    hl->setDefinition(definitionNamed(m_definition));
}

void SqlDocument::setDefinition(const QString &name)
{
    const QString effective = name.isEmpty() ? QStringLiteral("SQL") : name;
    if (effective == m_definition)
        return;
    m_definition = effective;
    applyDefinition(); // setDefinition() rehighlights
    emit definitionChanged();
}

void SqlDocument::setTheme(ThemeManager *theme)
{
    if (theme == m_theme)
        return;
    if (m_theme)
        m_theme->disconnect(this);
    m_theme = theme;
    if (m_theme) {
        connect(m_theme, &QObject::destroyed, this, [this] {
            m_theme = nullptr;
            if (m_highlighter)
                static_cast<SqlHighlighter *>(m_highlighter)->setThemeManager(nullptr);
        });
        connect(m_theme, &ThemeManager::themeChanged, this, [this] {
            if (auto *hl = static_cast<SqlHighlighter *>(m_highlighter))
                hl->rehighlight();
        });
    }
    if (auto *hl = static_cast<SqlHighlighter *>(m_highlighter)) {
        hl->setThemeManager(m_theme);
        hl->rehighlight();
    }
    emit themeChanged();
}

int SqlDocument::lineOf(int position) const
{
    return m_document ? m_document->findBlock(position).blockNumber() + 1 : 1;
}

int SqlDocument::columnOf(int position) const
{
    if (!m_document)
        return 1;
    const QTextBlock block = m_document->findBlock(position);
    return block.isValid() ? position - block.position() + 1 : 1;
}

int SqlDocument::outdent(int position)
{
    if (!m_document)
        return 0;
    const QTextBlock block = m_document->findBlock(position);
    if (!block.isValid())
        return 0;
    const QString text = block.text();
    int n = 0;
    if (text.startsWith(QLatin1Char('\t'))) {
        n = 1;
    } else {
        while (n < 4 && n < text.size() && text[n] == QLatin1Char(' '))
            ++n;
    }
    if (n > 0) {
        QTextCursor cursor(block);
        cursor.setPosition(block.position() + n, QTextCursor::KeepAnchor);
        cursor.removeSelectedText();
    }
    return n;
}

namespace {

// Characters of indentation one outdent removes from `text`.
int outdentWidth(const QString &text)
{
    if (text.startsWith(QLatin1Char('\t')))
        return 1;
    int n = 0;
    while (n < 4 && n < text.size() && text[n] == QLatin1Char(' '))
        ++n;
    return n;
}

} // namespace

QVariantMap SqlDocument::indentLines(int start, int end)
{
    QVariantMap result { { QStringLiteral("start"), start }, { QStringLiteral("end"), end } };
    if (!m_document || end < start)
        return result;
    QTextBlock block = m_document->findBlock(start);
    if (!block.isValid())
        return result;
    // Collect the positions first: every insertion shifts the blocks after it.
    std::vector<int> positions;
    for (; block.isValid() && block.position() <= end; block = block.next()) {
        if (block.position() == end && end > start)
            break;
        if (block.length() > 1) // not an empty line
            positions.push_back(block.position());
    }
    if (positions.empty())
        return result;
    QTextCursor cursor(m_document);
    cursor.beginEditBlock();
    int added = 0;
    for (const int pos : positions) {
        cursor.setPosition(pos + added);
        cursor.insertText(QStringLiteral("\t"));
        ++added;
    }
    cursor.endEditBlock();
    result[QStringLiteral("start")] = positions.front() <= start ? start + 1 : start;
    result[QStringLiteral("end")] = end + added;
    return result;
}

QVariantMap SqlDocument::outdentLines(int start, int end)
{
    QVariantMap result { { QStringLiteral("start"), start }, { QStringLiteral("end"), end } };
    if (!m_document || end < start)
        return result;
    QTextBlock block = m_document->findBlock(start);
    if (!block.isValid())
        return result;
    // Collect the work first: removing text shifts the positions of the blocks after it.
    struct Cut
    {
        int pos;
        int n;
    };
    std::vector<Cut> cuts;
    for (; block.isValid() && block.position() <= end; block = block.next()) {
        if (block.position() == end && end > start)
            break;
        if (const int n = outdentWidth(block.text()); n > 0)
            cuts.push_back({ block.position(), n });
    }
    if (cuts.empty())
        return result;
    QTextCursor cursor(m_document);
    cursor.beginEditBlock();
    int removed = 0;
    for (const Cut &c : cuts) {
        cursor.setPosition(c.pos - removed);
        cursor.setPosition(c.pos - removed + c.n, QTextCursor::KeepAnchor);
        cursor.removeSelectedText();
        removed += c.n;
    }
    cursor.endEditBlock();
    const Cut &first = cuts.front();
    const int newStart = first.pos <= start ? std::max(first.pos, start - first.n) : start;
    result[QStringLiteral("start")] = newStart;
    result[QStringLiteral("end")] = std::max(newStart, end - removed);
    return result;
}

void SqlDocument::replace(int start, int end, const QString &text)
{
    if (!m_document)
        return;
    const int size
        = static_cast<int>(m_document->characterCount()) - 1; // minus the final paragraph break
    start = std::clamp(start, 0, size);
    end = std::clamp(end, start, size);
    QTextCursor cursor(m_document);
    cursor.setPosition(start);
    cursor.setPosition(end, QTextCursor::KeepAnchor);
    cursor.insertText(text);
}

QVariantMap SqlDocument::find(const QString &needle, bool matchCase, bool wholeWord, bool regex,
                              int from, bool forward) const
{
    QVariantMap result { { u"count"_s, 0 },
                         { u"index"_s, 0 },
                         { u"start"_s, -1 },
                         { u"length"_s, 0 },
                         { u"error"_s, QString() } };
    if (!m_document || needle.isEmpty())
        return result;
    const QString text = m_document->toPlainText();
    const SearchResult found = searchText(text, needle, { matchCase, wholeWord, regex });
    result[u"error"_s] = found.error;
    const auto count = static_cast<qsizetype>(found.matches.size());
    result[u"count"_s] = static_cast<int>(count);
    if (count == 0)
        return result;
    qsizetype pick = 0;
    if (forward) {
        // First match starting at or after `from`; none left: wrap to the first.
        const auto it = std::find_if(found.matches.begin(), found.matches.end(),
                                     [from](const SearchMatch &m) { return m.start >= from; });
        pick = it == found.matches.end() ? 0 : it - found.matches.begin();
    } else {
        const auto it = std::find_if(found.matches.rbegin(), found.matches.rend(),
                                     [from](const SearchMatch &m) { return m.start < from; });
        pick = it == found.matches.rend() ? count - 1 : count - 1 - (it - found.matches.rbegin());
    }
    const SearchMatch &m = found.matches[static_cast<size_t>(pick)];
    result[u"index"_s] = static_cast<int>(pick + 1);
    result[u"start"_s] = static_cast<int>(m.start);
    result[u"length"_s] = static_cast<int>(m.length);
    return result;
}

int SqlDocument::replaceMatch(const QString &needle, const QString &replacement, bool matchCase,
                              bool wholeWord, bool regex, int start, int length)
{
    if (!m_document || needle.isEmpty() || start < 0 || length <= 0)
        return -1;
    const QString text = m_document->toPlainText();
    const SearchOptions options { matchCase, wholeWord, regex };
    const SearchResult found = searchText(text, needle, options);
    const auto it
        = std::find_if(found.matches.begin(), found.matches.end(), [&](const SearchMatch &m) {
              return m.start == start && m.length == length;
          });
    if (it == found.matches.end())
        return -1;
    const QString with = replacementFor(text, *it, needle, replacement, options);
    replace(start, start + length, with);
    return start + static_cast<int>(with.size());
}

QVariantMap SqlDocument::replaceAll(const QString &needle, const QString &replacement,
                                    bool matchCase, bool wholeWord, bool regex)
{
    QVariantMap result { { u"count"_s, 0 }, { u"error"_s, QString() } };
    if (!m_document || needle.isEmpty())
        return result;
    const QString text = m_document->toPlainText();
    const SearchOptions options { matchCase, wholeWord, regex };
    const ReplaceResult done = replaceAllText(text, needle, replacement, options);
    result[u"error"_s] = done.error;
    if (!done.error.isEmpty() || done.count == 0)
        return result;
    // From the last match to the first, so the earlier positions stay valid; one undo step.
    const SearchResult found = searchText(text, needle, options, text.size() + 1);
    QTextCursor cursor(m_document);
    cursor.beginEditBlock();
    for (auto it = found.matches.rbegin(); it != found.matches.rend(); ++it) {
        cursor.setPosition(static_cast<int>(it->start));
        cursor.setPosition(static_cast<int>(it->start + it->length), QTextCursor::KeepAnchor);
        cursor.insertText(replacementFor(text, *it, needle, replacement, options));
    }
    cursor.endEditBlock();
    result[u"count"_s] = static_cast<int>(done.count);
    return result;
}

QVariantMap SqlDocument::formatSql(int start, int end)
{
    QVariantMap result { { u"start"_s, -1 }, { u"end"_s, -1 } };
    if (!m_document)
        return result;
    const QString text = m_document->toPlainText();
    const int size = static_cast<int>(text.size());
    start = std::clamp(start, 0, size);
    end = std::clamp(end, start, size);
    if (end == start) {
        start = 0;
        end = size;
    }
    const QString original = text.mid(start, end - start);
    const QString formatted = quarry::formatSql(original);
    if (formatted == original)
        return result;
    replace(start, end, formatted);
    result[u"start"_s] = start;
    result[u"end"_s] = start + static_cast<int>(formatted.size());
    return result;
}

} // namespace quarry::ui
