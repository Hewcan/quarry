// A process that spawns a child of its own, for tst_process_tree. `fake_tree parent <pidfile>`
// starts `fake_tree child <pidfile>` right away (no delay: the tree kill must not miss it) and
// sleeps; the child writes its pid to <pidfile> and sleeps. Both give up after a minute.
#include <QCoreApplication>
#include <QFile>
#include <QProcess>
#include <QString>
#include <QThread>

int main(int argc, char *argv[])
{
    const QCoreApplication app(argc, argv);
    const QStringList args = QCoreApplication::arguments();
    if (args.size() < 3)
        return 2;
    if (args.at(1) == QLatin1String("parent")) {
        QProcess child; // same process group / job as this one, unlike startDetached
        child.setProgram(QCoreApplication::applicationFilePath());
        child.setArguments({ QStringLiteral("child"), args.at(2) });
        child.start();
        child.waitForStarted();
        QThread::sleep(60);
        return 0;
    }
    QFile file(args.at(2));
    if (file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        file.write(QByteArray::number(QCoreApplication::applicationPid()));
        file.close();
    }
    QThread::sleep(60);
    return 0;
}
