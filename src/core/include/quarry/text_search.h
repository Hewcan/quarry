#pragma once

#include <QString>
#include <QStringView>

#include <vector>

namespace quarry {

struct SearchOptions
{
    bool matchCase = false;
    bool wholeWord = false;
    bool regex = false;
};

struct SearchMatch
{
    qsizetype start = 0;
    qsizetype length = 0;
};

struct SearchResult
{
    std::vector<SearchMatch> matches; // in order, never empty-length, at most `limit`
    bool truncated = false;           // more than `limit` matches exist
    QString error;                    // invalid regex: matches is empty
};

// All matches of `needle` in `text` (plain text or regular expression). An empty needle matches
// nothing. Zero-length regex matches are skipped.
SearchResult searchText(QStringView text, QStringView needle, const SearchOptions &options,
                        qsizetype limit = 100000);

struct ReplaceResult
{
    QString text;
    qsizetype count = 0;
    QString error;
};

// What replaces one match. Plain mode: `replacement` as is. Regex mode: $0..$9 are the groups
// and $$ is a literal dollar.
QString replacementFor(QStringView text, const SearchMatch &match, QStringView needle,
                       QStringView replacement, const SearchOptions &options);

// Replaces every match. Regex errors come back in `error` with the text untouched.
ReplaceResult replaceAllText(QStringView text, QStringView needle, QStringView replacement,
                             const SearchOptions &options);

} // namespace quarry
