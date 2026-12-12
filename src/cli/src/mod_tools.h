#pragma once

#include <QByteArray>
#include <QList>
#include <QString>
#include <QVariantMap>

class QTextStream;

namespace quarry::cli {

// What `quarry mod new` makes.
struct ScaffoldResult
{
    QString directory;
    QStringList files; // relative to `directory`
    QString error; // empty on success

    [[nodiscard]] bool ok() const { return error.isEmpty(); }
};

// Creates `<parentDir>/<id>/` with mod.json, main.js and tests/main.test.js. Refuses an invalid id
// or a folder that already exists, and never touches existing files.
ScaffoldResult createModTemplate(const QString &parentDir, const QString &id);

struct ValidationIssue
{
    bool isError = false; // otherwise a warning
    QString message;
};

struct ValidationReport
{
    QList<ValidationIssue> issues;

    [[nodiscard]] int errorCount() const;
    [[nodiscard]] int warningCount() const;
    [[nodiscard]] bool ok() const { return errorCount() == 0; }
};

// Checks manifest, permissions and syntax without running any of the mod's code.
ValidationReport validateModDirectory(const QString &directory);

// Syntax errors only (the source is compiled, never run). Empty string when it parses.
QString jsSyntaxError(const QByteArray &source, const QString &fileName);

struct TestSummary
{
    int passed = 0;
    int failed = 0;
};

// Activates the mod with fake data, runs each of its commands, then every tests/*.test.js, and
// prints one TAP-like line per check.
TestSummary runModTests(const QString &directory, QTextStream &out);

// What `schema()` and `results()` return to a mod under test; the real app's providers follow the
// same shapes (docs/MODS.md).
QVariantMap sampleSchema();
QVariantMap sampleResults();

} // namespace quarry::cli
