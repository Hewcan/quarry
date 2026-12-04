#include <quarry/process_tree.h>

#include <QElapsedTimer>
#include <QFile>
#include <QProcess>
#include <QTemporaryDir>
#include <QtTest>

#ifdef Q_OS_WIN
#include <Windows.h>
#else
#include <csignal>
#include <sys/types.h>
#endif

using quarry::ProcessTree;

namespace {

bool isAlive(qint64 pid)
{
#ifdef Q_OS_WIN
    HANDLE handle = OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE,
                                static_cast<DWORD>(pid));
    if (handle == nullptr)
        return false;
    const bool alive = WaitForSingleObject(handle, 0) == WAIT_TIMEOUT;
    CloseHandle(handle);
    return alive;
#else
    return ::kill(static_cast<pid_t>(pid), 0) == 0;
#endif
}

} // namespace

class TstProcessTree : public QObject
{
    Q_OBJECT

private:
    // Starts fake_tree like the runners do and waits for its child to report its pid.
    static qint64 startTree(QProcess &process, ProcessTree &tree, const QString &pidFile)
    {
        ProcessTree::prepare(process);
        QObject::connect(&process, &QProcess::started, &process, [&] { tree.adopt(process); });
        process.setProgram(QStringLiteral(QUARRY_FAKE_TREE));
        process.setArguments({ QStringLiteral("parent"), pidFile });
        process.start();
        if (!process.waitForStarted(10000))
            return 0;
        QElapsedTimer timer;
        timer.start();
        while (timer.elapsed() < 10000) {
            QFile file(pidFile);
            if (file.open(QIODevice::ReadOnly)) {
                const qint64 pid = file.readAll().toLongLong();
                if (pid > 0)
                    return pid;
            }
            QTest::qWait(50);
        }
        return 0;
    }

    static bool waitDead(qint64 pid)
    {
        QElapsedTimer timer;
        timer.start();
        while (timer.elapsed() < 10000) {
            if (!isAlive(pid))
                return true;
            QTest::qWait(50);
        }
        return false;
    }

private slots:
    void killTakesTheGrandchildToo()
    {
        const QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QProcess process;
        ProcessTree tree;
        const qint64 child = startTree(process, tree, dir.filePath(QStringLiteral("pid")));
        QVERIFY2(child > 0, "the grandchild never reported its pid");
        QVERIFY(isAlive(child));
        const qint64 parent = process.processId();

        tree.kill(process);
        QVERIFY(process.waitForFinished(10000));
        QVERIFY2(waitDead(child), "the grandchild survived the tree kill");
        QVERIFY(!isAlive(parent));
    }

    void killWithoutAdoptStillKillsTheProcess()
    {
        // A process that failed before adopt() (or one that is not a tree) is still killed.
        QProcess process;
        ProcessTree tree;
        process.setProgram(QStringLiteral(QUARRY_FAKE_TREE));
        process.setArguments({ QStringLiteral("child"), QStringLiteral("unused.pid") });
        process.start();
        QVERIFY(process.waitForStarted(10000));
        tree.kill(process);
        QVERIFY(process.waitForFinished(10000));
    }
};

QTEST_MAIN(TstProcessTree)
#include "tst_process_tree.moc"
