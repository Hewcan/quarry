#include "ui/command.h"
#include "ui/command_registry.h"
#include "ui/layout_config.h"
#include "ui/layout_document.h"
#include "ui/theme_manager.h"
#include "ui/toml_parser.h"

#include <QFile>
#include <QSettings>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

using namespace quarry::ui;

class TstLayoutConfig : public QObject
{
    Q_OBJECT

    QTemporaryDir m_dir;

    static void write(const QString &path, const QString &text)
    {
        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
        f.write(text.toUtf8());
    }

private slots:
    void initTestCase()
    {
        QVERIFY(m_dir.isValid());
        QCoreApplication::setOrganizationName(QStringLiteral("QuarryTest"));
        QCoreApplication::setApplicationName(QStringLiteral("tst_layout_config"));
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, m_dir.path());
        QSettings::setDefaultFormat(QSettings::IniFormat);
    }

    void tomlParsesTheSubset()
    {
        const TomlResult r = parseToml(QStringLiteral("# c\n"
                                                      "top = 1_0\n"
                                                      "[a.b]\n"
                                                      "s = \"x\\ty\" # tail\n"
                                                      "lit = 'C:\\raw'\n"
                                                      "f = 1.5\n"
                                                      "t = true\n"
                                                      "\"quoted.key\" = \"v\"\n"
                                                      "list = [1,\n 2, # c\n 3,]\n"));
        QVERIFY2(r.ok(), qPrintable(r.error));
        QCOMPARE(r.table.value(QStringLiteral("top")).toInt(), 10);
        const QVariantMap b
            = r.table.value(QStringLiteral("a")).toMap().value(QStringLiteral("b")).toMap();
        QCOMPARE(b.value(QStringLiteral("s")).toString(), QStringLiteral("x\ty"));
        QCOMPARE(b.value(QStringLiteral("lit")).toString(), QStringLiteral("C:\\raw"));
        QCOMPARE(b.value(QStringLiteral("f")).toDouble(), 1.5);
        QCOMPARE(b.value(QStringLiteral("t")).toBool(), true);
        QCOMPARE(b.value(QStringLiteral("quoted.key")).toString(), QStringLiteral("v"));
        QCOMPARE(b.value(QStringLiteral("list")).toList().size(), 3);
    }

    void tomlReportsTheLine_data()
    {
        QTest::addColumn<QString>("text");
        QTest::addColumn<int>("line");
        QTest::newRow("no equals") << "a = 1\nb 2\n" << 2;
        QTest::newRow("bare word") << "\n\nb = yes\n" << 3;
        QTest::newRow("open string") << "a = \"x\n" << 1;
        QTest::newRow("duplicate key") << "a = 1\na = 2\n" << 2;
        QTest::newRow("duplicate table") << "[t]\n[t]\n" << 2;
        QTest::newRow("value then table") << "a = 1\n[a]\n" << 2;
        QTest::newRow("inline table") << "a = {x = 1}\n" << 1;
        QTest::newRow("array of tables") << "[[a]]\n" << 1;
        QTest::newRow("open array") << "a = [1,\n2\n" << 3;
        QTest::newRow("trailing junk") << "a = 1 2\n" << 1;
        QTest::newRow("nan") << "a = nan\n" << 1;
    }
    void tomlReportsTheLine()
    {
        QFETCH(QString, text);
        QFETCH(int, line);
        const TomlResult r = parseToml(text);
        QVERIFY(!r.ok());
        QCOMPARE(r.errorLine, line);
        QVERIFY(!r.error.isEmpty());
    }

    void defaultLayoutIsValid()
    {
        const LayoutParseResult r = parseLayout(defaultLayoutText());
        QVERIFY2(r.ok(), qPrintable(r.error));
        QCOMPARE(r.document.sidebarVisible, std::optional<bool>(true));
        QCOMPARE(r.document.resultsVisible, std::optional<bool>(false));
        QVERIFY(!r.document.sidebarWidth);
    }

    void documentValidates_data()
    {
        QTest::addColumn<QString>("text");
        QTest::newRow("unknown key") << "[sidebar]\nwidht = 3\n";
        QTest::newRow("unknown section") << "[sidbar]\nvisible = true\n";
        QTest::newRow("bad type") << "[sidebar]\nvisible = \"yes\"\n";
        QTest::newRow("too small") << "[sidebar]\nwidth = 5\n";
        QTest::newRow("float width") << "[sidebar]\nwidth = 300.5\n";
        QTest::newRow("bad mode") << "[theme]\nmode = \"neon\"\n";
        QTest::newRow("bad zoom") << "[theme]\nzoom = 5.0\n";
        QTest::newRow("bad version") << "version = 2\n";
        QTest::newRow("bad shortcut") << "[shortcuts]\n\"a.b\" = \"Ctrl+Bogus+\"\n";
        QTest::newRow("shortcut not text") << "[shortcuts]\n\"a.b\" = 3\n";
        QTest::newRow("section is a value") << "sidebar = 1\n";
    }
    void documentValidates()
    {
        QFETCH(QString, text);
        const LayoutParseResult r = parseLayout(text);
        QVERIFY(!r.ok());
    }

    void documentReadsValues()
    {
        const LayoutParseResult r = parseLayout(QStringLiteral(
            "[sidebar]\nwidth = 300\n[theme]\nmode = \"dark\"\nzoom = 1\n"
            "[shortcuts]\n\"editor.runAll\" = \"Ctrl+Shift+R\"\n\"view.zoomIn\" = \"\"\n"));
        QVERIFY2(r.ok(), qPrintable(r.error));
        QCOMPARE(r.document.sidebarWidth, std::optional<int>(300));
        QCOMPARE(r.document.zoom, std::optional<double>(1.0));
        QCOMPARE(r.document.shortcuts.value(QStringLiteral("editor.runAll")),
                 QStringLiteral("Ctrl+Shift+R"));
        QVERIFY(r.document.shortcuts.contains(QStringLiteral("view.zoomIn")));
        const QVariantMap m = r.document.toMap();
        QCOMPARE(m.value(QStringLiteral("sidebarWidth")).toInt(), 300);
        QVERIFY(!m.contains(QStringLiteral("resultsHeight")));
    }

    void configAppliesAndKeepsLastValidLayout()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        CommandRegistry registry;
        auto *cmd = new Command(&registry);
        cmd->setCommandId(QStringLiteral("editor.runAll"));
        cmd->setTitle(QStringLiteral("Run all"));
        cmd->setShortcut(QStringLiteral("Ctrl+Shift+Return"));
        cmd->setAlternateShortcut(QStringLiteral("F5"));
        QVERIFY(registry.registerCommand(cmd));

        LayoutConfig config;
        config.setConfigDir(dir.path());
        config.attach(&registry, nullptr);
        QSignalSpy reloaded(&config, &LayoutConfig::reloaded);
        QSignalSpy applied(&config, &LayoutConfig::applyRequested);

        // No file: accepted, nothing to apply.
        config.reload();
        QTRY_COMPARE(reloaded.count(), 1);
        QVERIFY(reloaded.last().at(0).toBool());
        QVERIFY(!config.hasError());
        QVERIFY(applied.last().at(0).toMap().isEmpty());

        write(config.filePath(),
              QStringLiteral("[sidebar]\nwidth = 280\n[shortcuts]\n"
                             "\"editor.runAll\" = \"Ctrl+R\"\n\"no.such\" = \"Ctrl+Q\"\n"));
        config.reload();
        QTRY_COMPARE(reloaded.count(), 2);
        QVERIFY(reloaded.last().at(0).toBool());
        QCOMPARE(applied.last().at(0).toMap().value(QStringLiteral("sidebarWidth")).toInt(), 280);
        QCOMPARE(cmd->shortcut(), QStringLiteral("Ctrl+R"));
        QVERIFY(cmd->alternateShortcut().isEmpty());
        QCOMPARE(config.warnings().size(), 1);

        // A broken save: the error says where, and the layout in force does not change.
        const int appliedBefore = applied.count();
        write(config.filePath(), QStringLiteral("[sidebar]\nwidth = 280\nvisible = maybe\n"));
        config.reload();
        QTRY_COMPARE(reloaded.count(), 3);
        QVERIFY(!reloaded.last().at(0).toBool());
        QVERIFY(config.hasError());
        QVERIFY2(config.error().contains(QLatin1String("layout.toml:3")),
                 qPrintable(config.error()));
        QCOMPARE(applied.count(), appliedBefore);
        QCOMPARE(cmd->shortcut(), QStringLiteral("Ctrl+R"));
        QCOMPARE(config.current().sidebarWidth, std::optional<int>(280));

        // Fixed again: the error clears; dropping the shortcut restores the original ones.
        write(config.filePath(), QStringLiteral("[sidebar]\nvisible = false\n"));
        config.reload();
        QTRY_COMPARE(reloaded.count(), 4);
        QVERIFY(!config.hasError());
        QCOMPARE(cmd->shortcut(), QStringLiteral("Ctrl+Shift+Return"));
        QCOMPARE(cmd->alternateShortcut(), QStringLiteral("F5"));
        QCOMPARE(applied.last().at(0).toMap().value(QStringLiteral("sidebarVisible")).toBool(),
                 false);
    }

    void configAppliesTheme()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        ThemeManager theme;
        LayoutConfig config;
        config.setConfigDir(dir.path());
        config.attach(nullptr, &theme);
        QSignalSpy reloaded(&config, &LayoutConfig::reloaded);
        write(config.filePath(),
              QStringLiteral("[theme]\nmode = \"dark\"\ndensity = \"comfortable\"\nzoom = 1.2\n"));
        config.reload();
        QTRY_COMPARE(reloaded.count(), 1);
        QCOMPARE(theme.mode(), ThemeManager::Mode::Dark);
        QCOMPARE(theme.density(), ThemeManager::Density::Comfortable);
        QCOMPARE(theme.zoom(), 1.2);
    }

    void hotReloadOnSave()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        LayoutConfig config;
        config.setConfigDir(dir.path());
        QSignalSpy reloaded(&config, &LayoutConfig::reloaded);
        QSignalSpy applied(&config, &LayoutConfig::applyRequested);
        config.start();
        QTRY_COMPARE_WITH_TIMEOUT(reloaded.count(), 1, 5000);

        write(config.filePath(), QStringLiteral("[results]\nheight = 222\n"));
        QTRY_VERIFY_WITH_TIMEOUT(applied.count() >= 2, 10000);
        QCOMPARE(applied.last().at(0).toMap().value(QStringLiteral("resultsHeight")).toInt(), 222);

        write(config.filePath(), QStringLiteral("[results]\nheight = \n"));
        QTRY_VERIFY_WITH_TIMEOUT(config.hasError(), 10000);
        QCOMPARE(config.current().resultsHeight, std::optional<int>(222));
    }

    void createsTheDefaultFileOnce()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        LayoutConfig config;
        config.setConfigDir(dir.path() + QLatin1String("/sub"));
        QSignalSpy created(&config, &LayoutConfig::defaultFileCreated);
        config.createDefaultFile();
        QTRY_COMPARE(created.count(), 1);
        QVERIFY(created.last().at(0).toBool());
        QVERIFY(QFile::exists(config.filePath()));

        write(config.filePath(), QStringLiteral("[sidebar]\nwidth = 200\n"));
        config.createDefaultFile();
        QTRY_COMPARE(created.count(), 2);
        QFile f(config.filePath());
        QVERIFY(f.open(QIODevice::ReadOnly));
        QVERIFY(f.readAll().contains("width = 200")); // never overwritten
    }
};

QTEST_MAIN(TstLayoutConfig)
#include "tst_layout_config.moc"
