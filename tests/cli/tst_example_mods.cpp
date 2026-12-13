#include "mod_tools.h"

#include <QtTest>

using namespace quarry::cli;

// The mods in examples/mods are documentation people copy: each must pass the same checks a mod
// author is told to run, so the guide and the examples cannot drift apart.
class TstExampleMods : public QObject
{
    Q_OBJECT
    static QStringList exampleDirs()
    {
        const QDir root(QStringLiteral(QUARRY_SOURCE_DIR "/examples/mods"));
        QStringList dirs;
        for (const QString &name : root.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name)) {
            dirs.append(root.filePath(name));
        }
        return dirs;
    }

private slots:
    void test_theExamplesExist()
    {
        const QStringList names = [] {
            QStringList result;
            for (const QString &dir : exampleDirs()) {
                result.append(QFileInfo(dir).fileName());
            }
            return result;
        }();
        QCOMPARE(names,
                 (QStringList { QStringLiteral("example.dusk-theme"),
                                QStringLiteral("example.schema-markdown"),
                                QStringLiteral("example.sql-snippets") }));
    }

    void test_everyExampleValidatesWithoutWarnings()
    {
        for (const QString &dir : exampleDirs()) {
            const ValidationReport report = validateModDirectory(dir);
            for (const ValidationIssue &issue : report.issues) {
                QFAIL(qPrintable(
                    QStringLiteral("%1: %2").arg(QFileInfo(dir).fileName(), issue.message)));
            }
        }
    }

    void test_everyExampleHasPassingTests()
    {
        for (const QString &dir : exampleDirs()) {
            QString text;
            QTextStream out(&text);
            const TestSummary summary = runModTests(dir, out);
            out.flush();
            QVERIFY2(summary.failed == 0, qPrintable(QFileInfo(dir).fileName() + "\n" + text));
            QVERIFY2(text.contains("main.test.js >"),
                     qPrintable(QFileInfo(dir).fileName() + " has no tests"));
            QVERIFY(summary.passed >= 3);
        }
    }

    void test_theGuideNamesTheExamples()
    {
        QFile guide(QStringLiteral(QUARRY_SOURCE_DIR "/docs/AUTHORING.md"));
        QVERIFY(guide.open(QIODevice::ReadOnly));
        const QString text = QString::fromUtf8(guide.readAll());
        for (const QString &dir : exampleDirs()) {
            QVERIFY2(text.contains(QFileInfo(dir).fileName()), qPrintable(dir));
        }
        QVERIFY(text.contains(QStringLiteral("examples/layouts/focus.toml")));
    }
};

QTEST_GUILESS_MAIN(TstExampleMods)
#include "tst_example_mods.moc"
