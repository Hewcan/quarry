// quarry.com: the console twin of quarry.exe on Windows. quarry.exe is a GUI-subsystem program and
// cannot print to the terminal that started it; typing `quarry --docs` finds this one first
// (.com comes before .exe in PATHEXT). Other platforms use the one `quarry` binary.
#include "quarry/cli/cli.h"

#include <QCoreApplication>
#include <QStringConverter>
#include <QTextStream>

#include <cstdio>

int main(int argc, char *argv[])
{
    QCoreApplication app(argc, argv);
    QTextStream out(stdout);
    QTextStream err(stderr);
    out.setEncoding(QStringConverter::Utf8);
    err.setEncoding(QStringConverter::Utf8);
    const int code = quarry::cli::run(app.arguments(), out, err);
    out.flush();
    err.flush();
    return code;
}
