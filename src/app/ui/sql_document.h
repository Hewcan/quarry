#pragma once

#include "theme_manager.h"

#include <QObject>
#include <QQuickTextDocument>
#include <QString>
#include <QtQml/qqmlregistration.h>

class QTextDocument;

namespace quarry::ui {

// What the SQL editor needs from its QTextDocument: syntax highlighting by the dialect's
// KSyntaxHighlighting definition, colored with the Theme syntax tokens (so it follows theme
// switches live), and line/column of a position. Attach one to a TextEdit:
//   SqlDocument { textDocument: edit.textDocument; definition: "SQL"; theme: Theme }
class SqlDocument : public QObject
{
    Q_OBJECT
    QML_ELEMENT

    Q_PROPERTY(QQuickTextDocument *textDocument READ textDocument WRITE setTextDocument NOTIFY
                   textDocumentChanged FINAL)
    // KSyntaxHighlighting definition name; one that does not exist falls back to "SQL".
    Q_PROPERTY(
        QString definition READ definition WRITE setDefinition NOTIFY definitionChanged FINAL)
    Q_PROPERTY(quarry::ui::ThemeManager *theme READ theme WRITE setTheme NOTIFY themeChanged FINAL)

public:
    explicit SqlDocument(QObject *parent = nullptr);
    ~SqlDocument() override;

    QQuickTextDocument *textDocument() const { return m_quickDocument; }
    void setTextDocument(QQuickTextDocument *document);
    QString definition() const { return m_definition; }
    void setDefinition(const QString &name);
    ThemeManager *theme() const { return m_theme; }
    void setTheme(ThemeManager *theme);

    // Attaches to a plain document (tests, bench); QML uses textDocument.
    void attach(QTextDocument *document);

    // 1-based line and column (UTF-16 units) of a character position.
    Q_INVOKABLE int lineOf(int position) const;
    Q_INVOKABLE int columnOf(int position) const;
    // Removes one level of indentation (a tab, or up to four spaces) from the line holding
    // `position`. Returns how many characters were removed.
    Q_INVOKABLE int outdent(int position);
    // Tab / Shift+Tab over a selection [start, end): adds / removes one level of indentation on
    // every line it touches (a line where the selection ends at its very start is left out),
    // as one undo step. Returns the selection to restore: {start, end}.
    Q_INVOKABLE QVariantMap indentLines(int start, int end);
    Q_INVOKABLE QVariantMap outdentLines(int start, int end);
    // Replaces [start, end) by `text` as one undo step (a suggestion that was accepted).
    Q_INVOKABLE void replace(int start, int end, const QString &text);

    // Find (H25). Searches the whole text for `needle` and picks the match to go to: the first
    // one at or after `from` (forward) or the last one before it (backward), wrapping around.
    // Returns {count, index (1-based, 0 = none), start, length, error}; `error` is the text of an
    // invalid regular expression. Does not touch the document.
    Q_INVOKABLE QVariantMap find(const QString &needle, bool matchCase, bool wholeWord, bool regex,
                                 int from, bool forward) const;
    // Replaces the match at [start, start + length) (one undo step); returns the position after
    // the replacement, or -1 when that range no longer matches. In regex mode `replacement` may
    // use $0..$9.
    Q_INVOKABLE int replaceMatch(const QString &needle, const QString &replacement, bool matchCase,
                                 bool wholeWord, bool regex, int start, int length);
    // Replaces every match as one undo step. Returns {count, error}.
    Q_INVOKABLE QVariantMap replaceAll(const QString &needle, const QString &replacement,
                                       bool matchCase, bool wholeWord, bool regex);
    // Formats [start, end) as SQL, or the whole text when the range is empty (one undo step).
    // Returns the range the formatted text now occupies: {start, end}; unchanged text returns
    // {start: -1, end: -1}.
    Q_INVOKABLE QVariantMap formatSql(int start, int end);

    // Test access: the KSyntaxHighlighting::SyntaxHighlighter, null until a document is attached.
    QObject *highlighter() const { return m_highlighter; }

signals:
    void textDocumentChanged();
    void definitionChanged();
    void themeChanged();

private:
    void applyDefinition();
    void dropHighlighter();

    // Plain pointers: each is cleared by its own destroyed() signal (QPointer trips a false
    // positive of clang-analyzer in Qt's headers).
    QQuickTextDocument *m_quickDocument = nullptr;
    QTextDocument *m_document = nullptr;
    ThemeManager *m_theme = nullptr;
    QString m_definition = QStringLiteral("SQL");
    QObject *m_highlighter = nullptr; // child of the document, so it dies with it
};

} // namespace quarry::ui
