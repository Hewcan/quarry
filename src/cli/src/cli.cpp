#include "quarry/cli/cli.h"

#include "mod_tools.h"
#include "quarry/config_dir.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QTextStream>

namespace quarry::cli {

namespace {

constexpr auto kGuideResource = ":/quarry/cli/AUTHORING.md";

constexpr int kDone = 0;
constexpr int kProblems = 1;
constexpr int kUsage = 2;

const char *const kUsageText = R"(Quarry command line

  quarry --docs                     Print the guide for writing mods and layouts
  quarry mod new <id> [--dir <d>]   Create a mod from a template (default folder: <config>/mods)
  quarry mod validate <folder>      Check a mod's manifest, permissions and syntax
  quarry mod test <folder>          Run a mod with sample data and its tests/*.test.js
  quarry --help                     Show this text

<config> is $QUARRY_CONFIG_DIR, or ~/.config/quarry.
)";

int usage(QTextStream &err, const QString &problem)
{
    if (!problem.isEmpty()) {
        err << problem << "\n\n";
    }
    err << kUsageText;
    return kUsage;
}

int modNew(const QStringList &rest, QTextStream &out, QTextStream &err)
{
    QString id;
    QString parent = quarry::modsDir();
    for (qsizetype i = 0; i < rest.size(); ++i) {
        if (rest.at(i) == QLatin1String("--dir")) {
            if (i + 1 >= rest.size()) {
                return usage(err, QStringLiteral("--dir needs a folder"));
            }
            parent = rest.at(++i);
        } else if (id.isEmpty()) {
            id = rest.at(i);
        } else {
            return usage(err, QStringLiteral("Unexpected argument: %1").arg(rest.at(i)));
        }
    }
    if (id.isEmpty()) {
        return usage(err,
                     QStringLiteral("mod new needs an id, for example: quarry mod new acme.notes"));
    }
    const ScaffoldResult result = createModTemplate(parent, id);
    if (!result.ok()) {
        err << result.error << '\n';
        return kProblems;
    }
    // Agents look for AGENTS.md in the config folder (the parent of `mods`).
    if (QDir::cleanPath(parent) == QDir::cleanPath(quarry::modsDir())) {
        ensureAgentsFile(quarry::configDir());
    }
    out << "Created " << QDir::toNativeSeparators(result.directory) << '\n';
    for (const QString &file : result.files) {
        out << "  " << file << '\n';
    }
    out << "Next: quarry mod validate \"" << QDir::toNativeSeparators(result.directory)
        << "\" and quarry mod test \"" << QDir::toNativeSeparators(result.directory) << "\"\n";
    return kDone;
}

int modValidate(const QString &path, QTextStream &out)
{
    const ValidationReport report = validateModDirectory(path);
    for (const ValidationIssue &issue : report.issues) {
        out << (issue.isError ? "error: " : "warning: ") << issue.message << '\n';
    }
    out << (report.ok() ? "OK" : "FAILED") << ": " << report.errorCount() << " error(s), "
        << report.warningCount() << " warning(s)\n";
    return report.ok() ? kDone : kProblems;
}

int modTest(const QString &path, QTextStream &out)
{
    const TestSummary summary = runModTests(path, out);
    out << summary.passed << " passed, " << summary.failed << " failed\n";
    return summary.failed == 0 ? kDone : kProblems;
}

} // namespace

bool isCliInvocation(const QStringList &args)
{
    if (args.size() < 2) {
        return false;
    }
    const QString &first = args.at(1);
    return first == QLatin1String("--docs") || first == QLatin1String("--help")
        || first == QLatin1String("mod");
}

QString guideText()
{
    QFile file(QString::fromLatin1(kGuideResource));
    if (!file.open(QIODevice::ReadOnly)) {
        return {};
    }
    return QString::fromUtf8(file.readAll());
}

bool ensureAgentsFile(const QString &dir)
{
    const QString path = dir + QLatin1String("/AGENTS.md");
    if (QFileInfo::exists(path)) {
        return false;
    }
    const QString guide = guideText();
    if (guide.isEmpty() || !QDir().mkpath(dir)) {
        return false;
    }
    QSaveFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(guide.toUtf8()) >= 0 && file.commit();
}

int run(const QStringList &args, QTextStream &out, QTextStream &err)
{
    const QStringList rest = args.mid(1);
    if (rest.isEmpty() || rest.first() == QLatin1String("--help")) {
        out << kUsageText;
        return kDone;
    }
    if (rest.first() == QLatin1String("--docs")) {
        out << guideText();
        return kDone;
    }
    if (rest.first() == QLatin1String("mod")) {
        if (rest.size() < 2) {
            return usage(err, QStringLiteral("mod needs a command: new, validate or test"));
        }
        const QString &command = rest.at(1);
        const QStringList tail = rest.mid(2);
        if (command == QLatin1String("new")) {
            return modNew(tail, out, err);
        }
        if (command == QLatin1String("validate") || command == QLatin1String("test")) {
            if (tail.size() != 1) {
                return usage(err, QStringLiteral("mod %1 needs one folder").arg(command));
            }
            return command == QLatin1String("validate") ? modValidate(tail.first(), out)
                                                        : modTest(tail.first(), out);
        }
        return usage(err, QStringLiteral("Unknown mod command: %1").arg(command));
    }
    return usage(err, QStringLiteral("Unknown command: %1").arg(rest.first()));
}

} // namespace quarry::cli
