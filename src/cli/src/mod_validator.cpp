#include "mod_tools.h"
#include "quarry/mods/mod_manifest.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJSEngine>
#include <QRegularExpression>
#include <QSet>

#include <algorithm>
#include <map>

namespace quarry::cli {

using quarry::mods::ModPermission;

namespace {

constexpr qint64 kMaxManifestBytes = 64 << 10; // same limits as ModHost
constexpr qint64 kMaxScriptBytes = 1 << 20;

// The permission each `quarry.<name>` call needs; `log` and `apiVersion` need none.
const std::map<QString, ModPermission> &callPermissions()
{
    static const std::map<QString, ModPermission> map = {
        { QStringLiteral("registerCommand"), ModPermission::UiCommand },
        { QStringLiteral("notify"), ModPermission::UiNotify },
        { QStringLiteral("propose"), ModPermission::QueryPropose },
        { QStringLiteral("schema"), ModPermission::SchemaRead },
        { QStringLiteral("results"), ModPermission::ResultsRead },
        { QStringLiteral("registerPanel"), ModPermission::UiPanel },
        { QStringLiteral("registerContextAction"), ModPermission::UiMenu },
        { QStringLiteral("registerTheme"), ModPermission::UiTheme },
        { QStringLiteral("registerShortcut"), ModPermission::UiShortcut },
        { QStringLiteral("copyText"), ModPermission::ClipboardWrite },
    };
    return map;
}

// Calls that exist only since API v2.
const QSet<QString> &v2Calls()
{
    static const QSet<QString> calls = { QStringLiteral("copyText"), QStringLiteral("log") };
    return calls;
}

void add(ValidationReport &report, bool isError, const QString &message)
{
    report.issues.append({ isError, message });
}

std::optional<QByteArray> readLimited(const QString &path, qint64 maxBytes, QString *error)
{
    QFile file(path);
    if (!file.exists()) {
        *error = QStringLiteral("%1 was not found").arg(QDir::toNativeSeparators(path));
        return std::nullopt;
    }
    if (file.size() > maxBytes) {
        *error = QStringLiteral("%1 is too large (limit %2 KiB)")
                     .arg(QFileInfo(path).fileName())
                     .arg(maxBytes >> 10);
        return std::nullopt;
    }
    if (!file.open(QIODevice::ReadOnly)) {
        *error = QStringLiteral("%1 could not be read").arg(QDir::toNativeSeparators(path));
        return std::nullopt;
    }
    return file.readAll();
}

} // namespace

int ValidationReport::errorCount() const
{
    return static_cast<int>(
        std::count_if(issues.begin(), issues.end(), [](const auto &i) { return i.isError; }));
}

int ValidationReport::warningCount() const
{
    return static_cast<int>(issues.size()) - errorCount();
}

QString jsSyntaxError(const QByteArray &source, const QString &fileName)
{
    // A function expression is parsed but never called, so no mod code runs. The prefix stays on
    // the first line, which keeps the reported line numbers equal to the file's.
    QJSEngine engine;
    const QJSValue result = engine.evaluate(
        QStringLiteral("(function () {") + QString::fromUtf8(source) + QStringLiteral("\n})"),
        fileName);
    if (!result.isError()) {
        return {};
    }
    const int line = result.property(QStringLiteral("lineNumber")).toInt();
    const QString message = result.property(QStringLiteral("message")).toString();
    return line > 0 ? QStringLiteral("%1 (line %2)").arg(message).arg(line) : message;
}

ValidationReport validateModDirectory(const QString &directory)
{
    ValidationReport report;
    const QDir dir(directory);
    if (!dir.exists()) {
        add(report, true,
            QStringLiteral("%1 is not a folder").arg(QDir::toNativeSeparators(directory)));
        return report;
    }

    QString error;
    const std::optional<QByteArray> json
        = readLimited(dir.filePath(QStringLiteral("mod.json")), kMaxManifestBytes, &error);
    if (!json) {
        add(report, true, error);
        return report;
    }
    const mods::ModManifestParse parsed = mods::parseModManifest(*json, dir.absolutePath());
    if (!parsed.ok()) {
        add(report, true, QStringLiteral("mod.json: %1").arg(parsed.error));
        return report;
    }
    const mods::ModManifest &manifest = parsed.manifest;
    if (QFileInfo(dir.absolutePath()).fileName() != manifest.id) {
        add(report, false,
            QStringLiteral("The folder is named '%1' but the mod id is '%2'; keeping them equal "
                           "avoids confusion")
                .arg(QFileInfo(dir.absolutePath()).fileName(), manifest.id));
    }

    // Main file: must exist inside the folder and parse.
    const QFileInfo mainInfo(dir.filePath(manifest.mainFile));
    const QString canonicalDir = QDir(dir.absolutePath()).canonicalPath();
    if (mainInfo.canonicalFilePath().isEmpty() || !mainInfo.isFile()) {
        add(report, true,
            QStringLiteral("The main file '%1' was not found").arg(manifest.mainFile));
        return report;
    }
    if (!mainInfo.canonicalFilePath().startsWith(canonicalDir + QLatin1Char('/'))) {
        add(report, true,
            QStringLiteral("The main file '%1' is outside the mod's folder")
                .arg(manifest.mainFile));
        return report;
    }
    const std::optional<QByteArray> source
        = readLimited(mainInfo.canonicalFilePath(), kMaxScriptBytes, &error);
    if (!source) {
        add(report, true, error);
        return report;
    }
    const QString syntax = jsSyntaxError(*source, manifest.mainFile);
    if (!syntax.isEmpty()) {
        add(report, true, QStringLiteral("%1: syntax error: %2").arg(manifest.mainFile, syntax));
    }

    // Which API calls the code makes versus what the manifest asks for. A plain text scan, so a
    // call in a comment or a branch that never runs gives a warning, not an error.
    static const QRegularExpression callPattern(
        QStringLiteral(R"(\bquarry\s*\.\s*([A-Za-z_]\w*)\s*\()"));
    QSet<QString> used;
    const QString text = QString::fromUtf8(*source);
    for (auto it = callPattern.globalMatch(text); it.hasNext();) {
        used.insert(it.next().captured(1));
    }
    QSet<ModPermission> needed;
    QStringList sortedUsed(used.begin(), used.end());
    std::sort(sortedUsed.begin(), sortedUsed.end());
    for (const QString &name : std::as_const(sortedUsed)) {
        const auto needs = callPermissions().find(name);
        if (needs != callPermissions().end()) {
            needed.insert(needs->second);
            if (!manifest.requests(needs->second)) {
                add(report, false,
                    QStringLiteral("%1 calls quarry.%2() but mod.json does not ask for '%3'; the "
                                   "call will fail")
                        .arg(manifest.mainFile, name, mods::modPermissionId(needs->second)));
            }
        }
        if (v2Calls().contains(name) && manifest.apiVersion < 2) {
            add(report, false,
                QStringLiteral("quarry.%1() needs API version 2; set \"apiVersion\": 2 in mod.json")
                    .arg(name));
        }
    }
    if (text.contains(QRegularExpression(QStringLiteral(R"(\bconsole\s*\.)")))
        && manifest.apiVersion < 2) {
        add(report, false,
            QStringLiteral("console.* needs API version 2; set \"apiVersion\": 2 in mod.json"));
    }
    for (ModPermission permission : manifest.permissions) {
        if (!needed.contains(permission)) {
            add(report, false,
                QStringLiteral("mod.json asks for '%1' but the code never uses it; ask only for "
                               "what the mod needs")
                    .arg(mods::modPermissionId(permission)));
        }
    }

    // Panels registered with literal paths must exist.
    static const QRegularExpression panelPattern(QStringLiteral(
        R"(registerPanel\s*\(\s*(['"])[^'"]*\1\s*,\s*(['"])[^'"]*\2\s*,\s*(['"])([^'"]+)\3)"));
    for (auto it = panelPattern.globalMatch(text); it.hasNext();) {
        const QString qml = it.next().captured(4);
        if (!QFileInfo(dir.filePath(qml)).isFile()) {
            add(report, false,
                QStringLiteral("registerPanel points to '%1', which does not exist").arg(qml));
        }
    }

    // Test files must at least parse.
    const QDir testsDir(dir.filePath(QStringLiteral("tests")));
    const QStringList testFiles
        = testsDir.entryList({ QStringLiteral("*.test.js") }, QDir::Files, QDir::Name);
    for (const QString &file : testFiles) {
        const std::optional<QByteArray> testSource
            = readLimited(testsDir.filePath(file), kMaxScriptBytes, &error);
        if (!testSource) {
            add(report, true, error);
            continue;
        }
        const QString testSyntax = jsSyntaxError(*testSource, QStringLiteral("tests/") + file);
        if (!testSyntax.isEmpty()) {
            add(report, true, QStringLiteral("tests/%1: syntax error: %2").arg(file, testSyntax));
        }
    }
    return report;
}

} // namespace quarry::cli
