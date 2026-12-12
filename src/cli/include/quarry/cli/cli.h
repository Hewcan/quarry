#pragma once

#include <QString>
#include <QStringList>

class QTextStream;

namespace quarry::cli {

// `args` is the whole command line, program name first. True for the commands handled here
// (`--docs`, `--help`, `mod ...`); anything else belongs to the GUI.
[[nodiscard]] bool isCliInvocation(const QStringList &args);

// Runs one command. Exit code: 0 done, 1 the check or test found problems, 2 wrong usage.
int run(const QStringList &args, QTextStream &out, QTextStream &err);

// The authoring guide (docs/AUTHORING.md, embedded at build time).
[[nodiscard]] QString guideText();

// Writes `<dir>/AGENTS.md` with the guide when the file is missing. Never overwrites: the person
// may have edited it. Returns true when it wrote the file.
bool ensureAgentsFile(const QString &dir);

} // namespace quarry::cli
