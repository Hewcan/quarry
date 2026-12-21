#include <quarry/text_search.h>

#include <QRegularExpression>

namespace quarry {
namespace {

bool isWordChar(QChar c)
{
    return c.isLetterOrNumber() || c == u'_';
}

inline char16_t foldUnit(char16_t u)
{
    if (u < 0x80) {
        return (u >= u'A' && u <= u'Z') ? char16_t(u + 0x20) : u;
    }
    return QChar::toCaseFolded(u);
}

bool atWordBoundaries(QStringView text, qsizetype start, qsizetype length)
{
    const bool before = start > 0 && isWordChar(text[start - 1]);
    const bool after = start + length < text.size() && isWordChar(text[start + length]);
    // A needle that starts (ends) with a non-word char has no boundary to check on that side.
    const bool firstWord = isWordChar(text[start]);
    const bool lastWord = isWordChar(text[start + length - 1]);
    return !(firstWord && before) && !(lastWord && after);
}

QRegularExpression buildRegex(QStringView needle, const SearchOptions &options)
{
    QString pattern = needle.toString();
    if (options.wholeWord) {
        pattern = QStringLiteral("(?<![\\p{L}\\p{N}_])(?:") + pattern
            + QStringLiteral(")(?![\\p{L}\\p{N}_])");
    }
    QRegularExpression::PatternOptions po
        = QRegularExpression::MultilineOption | QRegularExpression::UseUnicodePropertiesOption;
    if (!options.matchCase) {
        po |= QRegularExpression::CaseInsensitiveOption;
    }
    return QRegularExpression(pattern, po);
}

// Replacement text for the match at match.start: $0..$9 are groups, $$ a dollar.
QString expandRegex(const QRegularExpression &re, QStringView text, const SearchMatch &match,
                    QStringView replacement)
{
    // The text was already matched once, so it is valid UTF-16; skip the per-call check.
    const QRegularExpressionMatch m
        = re.matchView(text, match.start, QRegularExpression::NormalMatch,
                       QRegularExpression::AnchorAtOffsetMatchOption
                           | QRegularExpression::DontCheckSubjectStringMatchOption);
    QString out;
    for (qsizetype i = 0; i < replacement.size(); ++i) {
        const QChar c = replacement[i];
        if (c == u'$' && i + 1 < replacement.size()) {
            const QChar d = replacement[i + 1];
            if (d == u'$') {
                out += u'$';
                ++i;
                continue;
            }
            if (d >= u'0' && d <= u'9') {
                if (m.hasMatch()) {
                    out += m.captured(d.digitValue());
                }
                ++i;
                continue;
            }
        }
        out += c;
    }
    return out;
}

} // namespace

SearchResult searchText(QStringView text, QStringView needle, const SearchOptions &options,
                        qsizetype limit)
{
    SearchResult result;
    if (needle.isEmpty()) {
        return result;
    }
    if (options.regex) {
        const QRegularExpression re = buildRegex(needle, options);
        if (!re.isValid()) {
            result.error = re.errorString();
            return result;
        }
        qsizetype pos = 0;
        while (pos <= text.size()) {
            // PCRE validates the whole subject on every call, which makes a long text with many
            // matches quadratic; once is enough (the first call, pos == 0, still checks).
            const QRegularExpressionMatch m
                = re.matchView(text, pos, QRegularExpression::NormalMatch,
                               pos == 0 ? QRegularExpression::NoMatchOption
                                        : QRegularExpression::DontCheckSubjectStringMatchOption);
            if (!m.hasMatch()) {
                break;
            }
            const qsizetype len = m.capturedLength();
            pos = m.capturedStart() + (len > 0 ? len : 1);
            if (len == 0) {
                continue;
            }
            if (qsizetype(result.matches.size()) >= limit) {
                result.truncated = true;
                break;
            }
            result.matches.push_back({ m.capturedStart(), len });
        }
        return result;
    }
    // Qt's case-insensitive indexOf is the slow path (it folds both sides through generic code);
    // a loop over raw UTF-16 units that folds one unit at a time is much cheaper. shortcut:
    // unit-wise folding, so "ß" does not match "SS"; when someone asks for full folding.
    std::u16string folded;
    for (const QChar c : needle) {
        folded += foldUnit(c.unicode());
    }
    const auto find = [&](qsizetype from) -> qsizetype {
        if (options.matchCase) {
            return text.indexOf(needle, from, Qt::CaseSensitive);
        }
        const char16_t *p = text.utf16();
        const qsizetype n = text.size();
        const qsizetype m = qsizetype(folded.size());
        const char16_t first = folded[0];
        for (qsizetype i = from; i + m <= n; ++i) {
            if (foldUnit(p[i]) != first) {
                continue;
            }
            qsizetype k = 1;
            while (k < m && foldUnit(p[i + k]) == folded[size_t(k)]) {
                ++k;
            }
            if (k == m) {
                return i;
            }
        }
        return -1;
    };
    qsizetype pos = 0;
    while ((pos = find(pos)) >= 0) {
        // Case folding can change the length in rare scripts; the needle length is what we
        // matched in UTF-16 units, which is what the editor positions use.
        const qsizetype len = needle.size();
        if (!options.wholeWord || atWordBoundaries(text, pos, len)) {
            if (qsizetype(result.matches.size()) >= limit) {
                result.truncated = true;
                break;
            }
            result.matches.push_back({ pos, len });
        }
        pos += len;
    }
    return result;
}

QString replacementFor(QStringView text, const SearchMatch &match, QStringView needle,
                       QStringView replacement, const SearchOptions &options)
{
    if (!options.regex) {
        return replacement.toString();
    }
    return expandRegex(buildRegex(needle, options), text, match, replacement);
}

ReplaceResult replaceAllText(QStringView text, QStringView needle, QStringView replacement,
                             const SearchOptions &options)
{
    ReplaceResult result;
    const SearchResult found = searchText(text, needle, options, text.size() + 1);
    if (!found.error.isEmpty()) {
        result.text = text.toString();
        result.error = found.error;
        return result;
    }
    const QRegularExpression re
        = options.regex ? buildRegex(needle, options) : QRegularExpression();
    qsizetype last = 0;
    for (const SearchMatch &m : found.matches) {
        result.text += text.mid(last, m.start - last);
        result.text
            += options.regex ? expandRegex(re, text, m, replacement) : replacement.toString();
        last = m.start + m.length;
    }
    result.text += text.mid(last);
    result.count = qsizetype(found.matches.size());
    return result;
}

} // namespace quarry
