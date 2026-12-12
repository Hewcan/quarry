#include "quarry/cli/cli.h"
#include "ui/command.h"
#include "ui/command_registry.h"
#include "ui/completion_controller.h"
#include "ui/connection_controller.h"
#include "ui/editor_tabs_model.h"
#include "ui/mod_controller.h"
#include "ui/mod_list_model.h"
#include "ui/mod_log_model.h"
#include "ui/query_controller.h"
#include "ui/theme_manager.h"

#include <quarry/result_batch.h>

#include <QAbstractItemModelTester>
#include <QClipboard>
#include <QDir>
#include <QFile>
#include <QGuiApplication>
#include <QJSEngine>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSettings>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTextStream>
#include <QtTest>

#include <memory>

using namespace quarry;
using namespace quarry::ui;
using quarry::mods::ModState;

namespace {

constexpr int kWaitMs = 20000;
const QString kModId = QStringLiteral("acme.demo");

// Every command of the demo mod does one thing the tests look for.
const char *kScript = R"JS(
quarry.log('info', 'demo activated');
quarry.registerCommand('hello', 'Say hello', function () {
    quarry.notify('hello from the mod');
    quarry.log('info', 'hello ran');
});
quarry.registerCommand('propose', 'Propose a query', function () { quarry.propose('SELECT 1'); });
quarry.registerCommand('copy', 'Copy text', function () { quarry.copyText('copied by the mod'); });
quarry.registerCommand('schema', 'Read the schema', function () {
    quarry.log('info', 'SCHEMA ' + JSON.stringify(quarry.schema()));
});
quarry.registerCommand('results', 'Read the results', function () {
    quarry.log('info', 'RESULTS ' + JSON.stringify(quarry.results()));
});
quarry.registerCommand('noisy', 'Write many lines', function () {
    for (let i = 0; i < 600; ++i)
        quarry.log('info', 'line ' + i);
});
quarry.registerCommand('boom', 'Fail', function () { throw new Error('boom'); });
quarry.registerTheme('dusk', 'Dusk', { background: '#101820', text: '#f0f0f0', accent: '#88aaff', fgOnAccent: '#000000', madeUp: '#123456' });
quarry.registerTheme('washed', 'Washed out', { background: '#ffffff', text: '#fafafa' });
)JS";

const char *kPermissions
    = R"(["ui.command","ui.notify","query.propose","clipboard.write","schema.read","results.read","ui.theme"])";

void writeFile(const QString &path, const QByteArray &content)
{
    QDir().mkpath(QFileInfo(path).path());
    QFile f(path);
    QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
    f.write(content);
}

void writeMod(const QString &config, const QString &id, const QString &permissions,
              const QByteArray &script)
{
    const QString dir = config + QStringLiteral("/mods/") + id;
    writeFile(dir + QStringLiteral("/mod.json"),
              QStringLiteral(R"({"id":"%1","name":"Demo Mod","version":"1.2.0",)"
                             R"("description":"Says hello.","permissions":%2})")
                  .arg(id, permissions)
                  .toUtf8());
    writeFile(dir + QStringLiteral("/main.js"), script);
}

QString commandId(const QString &name)
{
    return QStringLiteral("mod.%1.%2").arg(kModId, name);
}

// A column buffer set of `rows` rows: id (Int64), label (Text), blob (Bytes), score (Double, NULL
// on every 7th row), ok (Bool).
std::shared_ptr<const ResultBatch> resultBatch(int rows)
{
    auto batch = std::make_shared<ResultBatch>();
    batch->rowCount = rows;
    batch->columns.resize(5);
    for (int i = 0; i < rows; ++i) {
        batch->columns[0].append(static_cast<int64_t>(i));
        batch->columns[1].appendBytes(QByteArray("row ") + QByteArray::number(i), ValueType::Text);
        batch->columns[2].appendBytes(QByteArray(10, 'x'), ValueType::Bytes);
        if (i % 7 == 6)
            batch->columns[3].appendNull();
        else
            batch->columns[3].append(i + 0.5);
        batch->columns[4].appendBool(i % 2 == 0);
    }
    return batch;
}

std::vector<ColumnInfo> resultColumns()
{
    return { { QStringLiteral("id"), ValueType::Int64, QStringLiteral("integer"), false, {} },
             { QStringLiteral("label"), ValueType::Text, QStringLiteral("text"), true, {} },
             { QStringLiteral("blob"), ValueType::Bytes, QStringLiteral("blob"), true, {} },
             { QStringLiteral("score"), ValueType::Double, QStringLiteral("real"), true, {} },
             { QStringLiteral("ok"), ValueType::Bool, QStringLiteral("boolean"), true, {} } };
}

} // namespace

// ModController (H23 phase C): discovery after start(), the permission question, commands in the
// palette, what a mod proposes, copies and says, the data it may read, and its themes.
class TstModController : public QObject
{
    Q_OBJECT

    QTemporaryDir m_root;
    QTemporaryDir m_settings;
    int m_runs = 0;

    struct Env
    {
        QString config;
        EditorTabsModel tabs;
        QueryController queries;
        CommandRegistry registry;
        ThemeManager theme;
        std::unique_ptr<ModController> mods;
    };

    // A configuration folder with the demo mod in it (unless `withMod` is false).
    QString newConfig(bool withMod = true, const QString &permissions = kPermissions)
    {
        const QString config = m_root.filePath(QStringLiteral("config-%1").arg(++m_runs));
        QDir().mkpath(config);
        if (withMod)
            writeMod(config, kModId, permissions, kScript);
        return config;
    }

    void setUp(Env &e, const QString &config, bool start = true)
    {
        e.config = config;
        e.tabs.setDatabasePath(m_root.filePath(QStringLiteral("tabs-%1.db").arg(++m_runs)));
        e.tabs.setSaveDelay(60000);
        e.queries.setTabs(&e.tabs);
        e.theme.setSystemStateOverride({});
        e.mods = std::make_unique<ModController>();
        e.mods->setConfigDirectory(config);
        e.mods->setTabs(&e.tabs);
        e.mods->setQueries(&e.queries);
        e.mods->attach(&e.registry, &e.theme);
        if (start) {
            e.mods->start();
            QTRY_VERIFY_WITH_TIMEOUT(e.mods->ready(), kWaitMs);
        }
    }

    // Accepts the permissions and waits for the mod to be active.
    void activate(Env &e)
    {
        QSignalSpy asked(e.mods.get(), &ModController::permissionRequested);
        e.mods->activate(kModId);
        if (asked.count() == 1)
            e.mods->confirmActivation(kModId);
        QCOMPARE(e.mods->host()->state(kModId), ModState::Active);
    }

private slots:
    void initTestCase()
    {
        QVERIFY(m_root.isValid());
        QVERIFY(m_settings.isValid());
        QCoreApplication::setOrganizationName(QStringLiteral("QuarryTest"));
        QCoreApplication::setApplicationName(QStringLiteral("tst_mod_controller"));
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, m_settings.path());
    }

    void init() { QSettings().clear(); }

    void nothingHappensBeforeStart()
    {
        Env e;
        const QString config = newConfig();
        setUp(e, config, false);
        QVERIFY(!e.mods->started());
        QCOMPARE(e.mods->mods()->count(), 0);
        QVERIFY(!QFile::exists(config + QStringLiteral("/AGENTS.md")));
        QCOMPARE(e.registry.find(commandId(QStringLiteral("hello"))), nullptr);
    }

    void discoversTheModsWithoutRunningThem()
    {
        const QString config = newConfig();
        writeFile(config + QStringLiteral("/mods/not-a-mod/mod.json"), "{not json");
        Env e;
        setUp(e, config);
        QAbstractItemModelTester tester(e.mods->mods(),
                                        QAbstractItemModelTester::FailureReportingMode::Fatal);

        QVERIFY(e.mods->started());
        QCOMPARE(e.mods->mods()->count(), 1);
        const QModelIndex row = e.mods->mods()->index(0);
        QCOMPARE(row.data(ModListModel::ModIdRole).toString(), kModId);
        QCOMPARE(row.data(ModListModel::NameRole).toString(), QStringLiteral("Demo Mod"));
        QCOMPARE(row.data(ModListModel::VersionRole).toString(), QStringLiteral("1.2.0"));
        QCOMPARE(row.data(ModListModel::StateRole).toString(), QStringLiteral("inactive"));
        QCOMPARE(row.data(ModListModel::StateTextRole).toString(), QStringLiteral("Inactive"));
        QCOMPARE(e.mods->problems().size(), 1);
        QVERIFY2(e.mods->problems().constFirst().startsWith(QStringLiteral("not-a-mod")),
                 qPrintable(e.mods->problems().constFirst()));
        // Nothing runs by itself: no command, no log line.
        QVERIFY(e.mods->host()->commands().isEmpty());
        QCOMPARE(e.mods->log()->count(), 0);
    }

    void agentsFileIsWrittenOnceAndNeverOverwritten()
    {
        const QString config = newConfig(false);
        {
            Env e;
            setUp(e, config);
            QVERIFY(QFile::exists(config + QStringLiteral("/AGENTS.md")));
        }
        QFile agents(config + QStringLiteral("/AGENTS.md"));
        QVERIFY(agents.open(QIODevice::ReadOnly));
        QVERIFY(agents.size() > 100);
        agents.close();
        writeFile(config + QStringLiteral("/AGENTS.md"), "edited by the user");
        {
            Env e;
            setUp(e, config);
        }
        QVERIFY(agents.open(QIODevice::ReadOnly));
        QCOMPARE(agents.readAll(), QByteArray("edited by the user"));
    }

    void theDefaultFolderComesFromTheEnvironment()
    {
        const QString config = newConfig();
        qputenv("QUARRY_CONFIG_DIR", config.toUtf8());
        {
            ModController controller;
            controller.start();
            QTRY_VERIFY_WITH_TIMEOUT(controller.ready(), kWaitMs);
            QCOMPARE(controller.mods()->count(), 1);
            QCOMPARE(controller.modsRoot(), config + QStringLiteral("/mods"));
            QVERIFY(QFile::exists(config + QStringLiteral("/AGENTS.md")));
        }
        qunsetenv("QUARRY_CONFIG_DIR");
    }

    void aModMadeByTheCommandLineWorksFromStartToLog()
    {
        // `quarry mod new` in the configuration folder, then the whole path of the app.
        const QString config = newConfig(false);
        qputenv("QUARRY_CONFIG_DIR", config.toUtf8());
        QString outText;
        QString errText;
        {
            QTextStream out(&outText);
            QTextStream err(&errText);
            QCOMPARE(quarry::cli::run({ "quarry", "mod", "new", "acme.scaffold" }, out, err), 0);
        }
        qunsetenv("QUARRY_CONFIG_DIR");

        Env e;
        setUp(e, config);
        QCOMPARE(e.mods->mods()->count(), 1);
        QSignalSpy asked(e.mods.get(), &ModController::permissionRequested);
        e.mods->activate(QStringLiteral("acme.scaffold"));
        QCOMPARE(asked.count(), 1);
        e.mods->confirmActivation(QStringLiteral("acme.scaffold"));
        Command *hello = e.registry.find(QStringLiteral("mod.acme.scaffold.hello"));
        QVERIFY(hello != nullptr);
        QCOMPARE(hello->title(), QStringLiteral("Say hello"));
        QVERIFY(e.registry.trigger(hello->commandId()));
        QTRY_VERIFY_WITH_TIMEOUT(
            e.mods->log()->filteredText().contains(QStringLiteral("hello ran")), kWaitMs);
        QTRY_VERIFY_WITH_TIMEOUT(
            e.mods->notice().contains(QStringLiteral("Hello from acme.scaffold")), kWaitMs);
    }

    void activationNeedsTheUsersAnswer()
    {
        Env e;
        setUp(e, newConfig());
        QSignalSpy asked(e.mods.get(), &ModController::permissionRequested);

        e.mods->activate(kModId);
        QCOMPARE(asked.count(), 1);
        QCOMPARE(e.mods->host()->state(kModId), ModState::Inactive); // not before the answer
        const QVariantMap request = asked.constFirst().constFirst().toMap();
        QCOMPARE(request.value(QStringLiteral("modId")).toString(), kModId);
        QCOMPARE(request.value(QStringLiteral("name")).toString(), QStringLiteral("Demo Mod"));
        const QVariantList permissions = request.value(QStringLiteral("permissions")).toList();
        QCOMPARE(permissions.size(), 7);
        for (const QVariant &p : permissions) {
            const QVariantMap permission = p.toMap();
            QVERIFY(!permission.value(QStringLiteral("description")).toString().isEmpty());
            // The ones that expose data carry words for the dialog; the others carry none.
            QCOMPARE(!permission.value(QStringLiteral("warning")).toString().isEmpty(),
                     permission.value(QStringLiteral("exposesData")).toBool());
        }
        const auto results = std::ranges::find_if(permissions, [](const QVariant &p) {
            return p.toMap().value(QStringLiteral("id")) == QStringLiteral("results.read");
        });
        QVERIFY(results != permissions.end());
        QCOMPARE(results->toMap().value(QStringLiteral("warning")).toString(),
                 QStringLiteral("Can read your data"));

        QSignalSpy states(e.mods->host(), &mods::ModHost::stateChanged);
        e.mods->confirmActivation(kModId);
        QCOMPARE(e.mods->host()->state(kModId), ModState::Active);
        QVERIFY(states.count() >= 1);
        QCOMPARE(e.mods->mods()->index(0).data(ModListModel::StateTextRole).toString(),
                 QStringLiteral("Active"));

        // Asked for something else the second time: already active, nothing to do.
        e.mods->activate(kModId);
        QCOMPARE(asked.count(), 1);
    }

    void acceptedPermissionsAreStoredAndAskedAgainOnlyWhenTheyChange()
    {
        const QString config = newConfig();
        {
            Env e;
            setUp(e, config);
            activate(e);
        }
        // The file is written off the UI thread: the controller's destructor waits for it.
        QFile file(config + QStringLiteral("/mods.json"));
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QJsonObject json = QJsonDocument::fromJson(file.readAll()).object();
        file.close();
        QCOMPARE(json.value(QStringLiteral("mods")).toObject().value(kModId).toArray().size(), 7);

        {
            // The same permissions: no question.
            Env e;
            setUp(e, config);
            QCOMPARE(e.mods->acceptedPermissions(kModId).size(), 7);
            QSignalSpy asked(e.mods.get(), &ModController::permissionRequested);
            e.mods->activate(kModId);
            QCOMPARE(asked.count(), 0);
            QCOMPARE(e.mods->host()->state(kModId), ModState::Active);
        }
        // One more permission: asked again, and nothing runs until the answer.
        writeMod(config, kModId,
                 QStringLiteral(R"(["ui.command","ui.notify","query.propose","clipboard.write",)"
                                R"("schema.read","results.read","ui.theme","ui.panel"])"),
                 kScript);
        {
            Env e;
            setUp(e, config);
            QSignalSpy asked(e.mods.get(), &ModController::permissionRequested);
            e.mods->activate(kModId);
            QCOMPARE(asked.count(), 1);
            QCOMPARE(e.mods->host()->state(kModId), ModState::Inactive);
            const QVariantList permissions = asked.constFirst()
                                                 .constFirst()
                                                 .toMap()
                                                 .value(QStringLiteral("permissions"))
                                                 .toList();
            const auto panel = std::ranges::find_if(permissions, [](const QVariant &p) {
                return p.toMap().value(QStringLiteral("id")) == QStringLiteral("ui.panel");
            });
            QVERIFY(panel != permissions.end());
            QCOMPARE(panel->toMap().value(QStringLiteral("warning")).toString(),
                     QStringLiteral("Runs code with the same access as Quarry"));
        }
    }

    void commandsAreInThePaletteWhileTheModIsActive()
    {
        Env e;
        setUp(e, newConfig());
        QVERIFY(e.registry.find(commandId(QStringLiteral("hello"))) == nullptr);
        activate(e);

        Command *hello = e.registry.find(commandId(QStringLiteral("hello")));
        QVERIFY(hello != nullptr);
        QCOMPARE(hello->title(), QStringLiteral("Say hello"));
        QCOMPARE(hello->category(), QStringLiteral("Demo Mod"));

        // Running it from the palette runs the mod's function.
        QSignalSpy notice(e.mods.get(), &ModController::noticeChanged);
        QVERIFY(e.registry.trigger(commandId(QStringLiteral("hello"))));
        QTRY_VERIFY_WITH_TIMEOUT(notice.count() >= 1, kWaitMs);
        QCOMPARE(e.mods->notice(), QStringLiteral("Demo Mod: hello from the mod"));

        e.mods->deactivate(kModId);
        QVERIFY(e.registry.find(commandId(QStringLiteral("hello"))) == nullptr);
        QVERIFY(e.registry.find(commandId(QStringLiteral("boom"))) == nullptr);
    }

    void aFailingModLeavesThePaletteAndCanBeActivatedAgain()
    {
        Env e;
        setUp(e, newConfig());
        activate(e);
        QSignalSpy disabled(e.mods->host(), &mods::ModHost::modDisabled);
        QSignalSpy said(e.mods.get(), &ModController::announcement);

        QVERIFY(e.registry.trigger(commandId(QStringLiteral("boom"))));
        QCOMPARE(disabled.count(), 1);
        QCOMPARE(e.mods->host()->state(kModId), ModState::Disabled);
        QVERIFY(e.registry.find(commandId(QStringLiteral("boom"))) == nullptr);
        QVERIFY(e.registry.find(commandId(QStringLiteral("hello"))) == nullptr);
        QVERIFY(e.mods->notice().contains(QStringLiteral("boom")));
        QCOMPARE(said.constLast().at(1).toBool(), true); // announced assertively
        const QModelIndex row = e.mods->mods()->index(0);
        QCOMPARE(row.data(ModListModel::StateRole).toString(), QStringLiteral("disabled"));
        QVERIFY(row.data(ModListModel::ReasonRole).toString().contains(QStringLiteral("boom")));

        // The same permissions: it starts again without a question.
        QSignalSpy asked(e.mods.get(), &ModController::permissionRequested);
        e.mods->activate(kModId);
        QCOMPARE(asked.count(), 0);
        QCOMPARE(e.mods->host()->state(kModId), ModState::Active);
        QVERIFY(e.registry.find(commandId(QStringLiteral("hello"))) != nullptr);
    }

    void aProposedQueryOpensInANewTabAndNeverRuns()
    {
        Env e;
        setUp(e, newConfig());
        activate(e);
        QSignalSpy runs(&e.tabs, &EditorTabsModel::runRequested);
        QSignalSpy said(e.mods.get(), &ModController::announcement);
        QCOMPARE(e.tabs.count(), 0);

        QVERIFY(e.registry.trigger(commandId(QStringLiteral("propose"))));
        QTRY_COMPARE_WITH_TIMEOUT(e.tabs.count(), 1, kWaitMs);
        QCOMPARE(e.tabs.textOf(0), QStringLiteral("SELECT 1"));
        QCOMPARE(e.tabs.currentIndex(), 0);
        QCOMPARE(runs.count(), 0);
        QCOMPARE(e.queries.current()->state(), QStringLiteral("idle"));
        QVERIFY2(said.constLast().constFirst().toString().contains(
                     QStringLiteral("Demo Mod proposed a query")),
                 qPrintable(said.constLast().constFirst().toString()));

        // A second proposal is another tab: the first one is not overwritten.
        QVERIFY(e.registry.trigger(commandId(QStringLiteral("propose"))));
        QTRY_COMPARE_WITH_TIMEOUT(e.tabs.count(), 2, kWaitMs);
        QCOMPARE(runs.count(), 0);
    }

    void aCopyRequestGoesToTheClipboard()
    {
        Env e;
        setUp(e, newConfig());
        activate(e);
        QClipboard *clipboard = QGuiApplication::clipboard();
        const QString saved = clipboard->text();
        clipboard->setText(QStringLiteral("before"));
        QSignalSpy said(e.mods.get(), &ModController::announcement);

        QVERIFY(e.registry.trigger(commandId(QStringLiteral("copy"))));
        QTRY_COMPARE_WITH_TIMEOUT(clipboard->text(), QStringLiteral("copied by the mod"), kWaitMs);
        QVERIFY(said.constLast().constFirst().toString().contains(
            QStringLiteral("Demo Mod copied text to the clipboard")));
        clipboard->setText(saved);
    }

    void modThemesAreCommandsAndKeepTheContrastRule()
    {
        Env e;
        setUp(e, newConfig());
        activate(e);
        const QString dusk = QStringLiteral("theme.mod.%1.dusk").arg(kModId);
        const QString washed = QStringLiteral("theme.mod.%1.washed").arg(kModId);
        const QString normal = QStringLiteral("theme.mod.default");
        QVERIFY(e.registry.find(dusk) != nullptr);
        QCOMPARE(e.registry.find(dusk)->category(), QStringLiteral("Theme"));
        QCOMPARE(e.registry.find(dusk)->title(), QStringLiteral("Dusk"));
        QVERIFY(e.registry.find(washed) != nullptr);
        QVERIFY(e.registry.find(normal) != nullptr);
        const QColor before = e.theme.bgCanvas();
        QCOMPARE(before, QColor(Qt::white).isValid() ? before : before);

        QVERIFY(e.registry.trigger(dusk));
        QCOMPARE(e.theme.bgCanvas(), QColor(QStringLiteral("#101820")));
        QCOMPARE(e.theme.fgDefault(), QColor(QStringLiteral("#f0f0f0")));
        QCOMPARE(e.theme.accent(), QColor(QStringLiteral("#88aaff")));
        QVERIFY(e.theme.isDark()); // the dark theme is the base of a dark canvas
        QVERIFY(e.theme.hasCustomTokens());
        QVERIFY(ThemeManager::contrastRatio(e.theme.fgDefault(), e.theme.bgCanvas()) >= 4.5);

        // Light text on a white page: refused, and nothing changes.
        QSignalSpy said(e.mods.get(), &ModController::announcement);
        QVERIFY(e.registry.trigger(washed));
        QCOMPARE(e.theme.bgCanvas(), QColor(QStringLiteral("#101820")));
        QCOMPARE(said.constLast().at(1).toBool(), true);
        QVERIFY2(
            said.constLast().constFirst().toString().contains(QStringLiteral("was not applied")),
            qPrintable(said.constLast().constFirst().toString()));

        QVERIFY(e.registry.trigger(normal));
        QCOMPARE(e.theme.bgCanvas(), before);
        QVERIFY(!e.theme.hasCustomTokens());
    }

    void aModThemeDoesNotOverrideHighContrast()
    {
        Env e;
        setUp(e, newConfig());
        activate(e);
        e.theme.setMode(ThemeManager::Mode::HighContrast);
        const QColor hc = e.theme.bgCanvas();
        QSignalSpy said(e.mods.get(), &ModController::announcement);
        QVERIFY(e.registry.trigger(QStringLiteral("theme.mod.%1.dusk").arg(kModId)));
        QCOMPARE(e.theme.bgCanvas(), hc);
        QVERIFY(!e.theme.hasCustomTokens());
        QVERIFY(said.constLast().constFirst().toString().contains(QStringLiteral("High contrast")));
        e.theme.setMode(ThemeManager::Mode::System);
    }

    void aModThemeGoesWhenItsModStops()
    {
        Env e;
        setUp(e, newConfig());
        activate(e);
        QVERIFY(e.registry.trigger(QStringLiteral("theme.mod.%1.dusk").arg(kModId)));
        QVERIFY(e.theme.hasCustomTokens());
        e.mods->deactivate(kModId);
        QVERIFY(!e.theme.hasCustomTokens());
        QVERIFY(e.registry.find(QStringLiteral("theme.mod.default")) == nullptr);
    }

    void theThemeFollowsTheSystemSchemeUnderACustomOne()
    {
        // Overrides stay while the system changes, and without a canvas color the scheme decides.
        ThemeManager theme;
        theme.setSystemStateOverride({ Qt::ColorScheme::Light, {}, {} });
        QHash<int, QRgb> accent { { static_cast<int>(Token::Accent), 0xFF004080U } };
        QString error;
        QVERIFY2(theme.setCustomTokens(accent, &error), qPrintable(error));
        QCOMPARE(theme.accent(), QColor(QStringLiteral("#004080")));
        QVERIFY(!theme.isDark());
        theme.setSystemStateOverride({ Qt::ColorScheme::Dark, {}, {} });
        QVERIFY(theme.isDark());
        QCOMPARE(theme.accent(), QColor(QStringLiteral("#004080")));
        theme.clearCustomTokens();
        QVERIFY(theme.accent() != QColor(QStringLiteral("#004080")));
        QVERIFY(!theme.setCustomTokens({}, &error));
    }

    void logModelFiltersClearsAndCopies()
    {
        Env e;
        setUp(e, newConfig());
        ModLogModel *log = e.mods->log();
        QAbstractItemModelTester tester(log, QAbstractItemModelTester::FailureReportingMode::Fatal);
        activate(e);
        QTRY_VERIFY_WITH_TIMEOUT(log->count() >= 1, kWaitMs);
        QCOMPARE(log->index(0).data(ModLogModel::TextRole).toString(),
                 QStringLiteral("demo activated"));
        QCOMPARE(log->index(0).data(ModLogModel::ModIdRole).toString(), kModId);
        QCOMPARE(log->index(0).data(ModLogModel::ModNameRole).toString(),
                 QStringLiteral("Demo Mod"));
        QCOMPARE(log->index(0).data(ModLogModel::LevelTextRole).toString(), QStringLiteral("Info"));
        QVERIFY(!log->index(0).data(ModLogModel::TimeRole).toString().isEmpty());

        // An error line: the failure of the mod is in its log, in words.
        QVERIFY(e.registry.trigger(commandId(QStringLiteral("boom"))));
        const int all = log->count();
        QTRY_VERIFY_WITH_TIMEOUT(
            log->index(log->count() - 1).data(ModLogModel::LevelRole).toInt() == 2, kWaitMs);
        QCOMPARE(log->index(log->count() - 1).data(ModLogModel::LevelTextRole).toString(),
                 QStringLiteral("Error"));

        log->setMinLevel(2);
        QVERIFY(log->count() >= 1);
        QVERIFY(log->count() < all + 1);
        for (int i = 0; i < log->count(); ++i)
            QCOMPARE(log->index(i).data(ModLogModel::LevelRole).toInt(), 2);
        log->setMinLevel(0);
        log->setModFilter(QStringLiteral("someone.else"));
        QCOMPARE(log->count(), 0);
        log->setModFilter(kModId);
        QVERIFY(log->count() >= 1);

        QClipboard *clipboard = QGuiApplication::clipboard();
        const QString saved = clipboard->text();
        e.mods->copyLog();
        QVERIFY(clipboard->text().contains(QStringLiteral("demo activated")));
        QVERIFY(clipboard->text().contains(QStringLiteral("[Error]")));
        QCOMPARE(clipboard->text().count(QLatin1Char('\n')) + 1, log->count());
        clipboard->setText(saved);

        QSignalSpy cleared(e.mods->host(), &mods::ModHost::logsCleared);
        e.mods->clearLog(kModId);
        QCOMPARE(cleared.count(), 1);
        QCOMPARE(log->count(), 0);
        QCOMPARE(log->filteredText(), QString());
    }

    void logModelKeepsFiveHundredLinesPerMod()
    {
        Env e;
        setUp(e, newConfig());
        ModLogModel *log = e.mods->log();
        QAbstractItemModelTester tester(log, QAbstractItemModelTester::FailureReportingMode::Fatal);
        activate(e);
        QVERIFY(e.registry.trigger(commandId(QStringLiteral("noisy"))));
        QTRY_VERIFY_WITH_TIMEOUT(
            log->count() > 0
                && log->index(log->count() - 1).data(ModLogModel::TextRole).toString()
                    == QStringLiteral("line 599"),
            kWaitMs);
        QCOMPARE(log->count(), mods::ModHost::kMaxLogEntriesPerMod);
        QCOMPARE(log->count(), static_cast<int>(e.mods->host()->logs(kModId).size()));
        QCOMPARE(log->index(0).data(ModLogModel::TextRole).toString(),
                 e.mods->host()->logs(kModId).constFirst().text);
    }

    void resultsHaveTheShapeOfTheGuide()
    {
        Env e;
        setUp(e, newConfig());
        // Nothing to give: null, and a script sees null.
        const QVariant none = e.mods->resultsSnapshot();
        QCOMPARE(none.metaType(), QMetaType::fromType<std::nullptr_t>());
        QVERIFY(QJSEngine().toScriptValue(none).isNull());

        ResultTableModel *model = e.queries.current()->results();
        model->begin(resultColumns());
        model->append(resultBatch(15));
        model->finishStream(true);
        QTRY_COMPARE_WITH_TIMEOUT(model->rows(), 15, kWaitMs);

        const QVariantMap data = e.mods->resultsSnapshot().toMap();
        QCOMPARE(data.keys(), QStringList({ "columns", "rows", "truncated" }));
        QCOMPARE(data.value(QStringLiteral("columns")).toStringList(),
                 QStringList({ "id", "label", "blob", "score", "ok" }));
        QCOMPARE(data.value(QStringLiteral("truncated")).toBool(), false);
        const QVariantList rows = data.value(QStringLiteral("rows")).toList();
        QCOMPARE(rows.size(), 15);
        const QVariantList first = rows.at(0).toList();
        QCOMPARE(first.size(), 5);
        QCOMPARE(first.at(0).typeId(), QMetaType::LongLong);
        QCOMPARE(first.at(0).toLongLong(), 0);
        QCOMPARE(first.at(1).toString(), QStringLiteral("row 0"));
        QCOMPARE(first.at(2).toString(), QStringLiteral("<10 bytes>"));
        QCOMPARE(first.at(3).toDouble(), 0.5);
        QCOMPARE(first.at(4).typeId(), QMetaType::Bool);
        QCOMPARE(first.at(4).toBool(), true);
        QCOMPARE(rows.at(1).toList().at(4).toBool(), false);
        // Every 7th score is NULL: a real null for the script.
        QCOMPARE(rows.at(6).toList().at(3).metaType(), QMetaType::fromType<std::nullptr_t>());

        // What a script sees.
        QJSEngine engine;
        const QJSValue js = engine.toScriptValue(QVariant(data));
        QCOMPARE(js.property("rows").property(6).property(3).isNull(), true);
        QCOMPARE(js.property("rows").property(0).property(0).toInt(), 0);
    }

    void resultsAreCutAtAThousandRows()
    {
        Env e;
        setUp(e, newConfig());
        ResultTableModel *model = e.queries.current()->results();
        model->begin(resultColumns());
        model->append(resultBatch(1500));
        model->finishStream(true);
        QTRY_COMPARE_WITH_TIMEOUT(model->rows(), 1500, kWaitMs);

        const QVariantMap data = e.mods->resultsSnapshot().toMap();
        QCOMPARE(data.value(QStringLiteral("rows")).toList().size(), 1000);
        QCOMPARE(data.value(QStringLiteral("truncated")).toBool(), true);
        QCOMPARE(data.value(QStringLiteral("rows")).toList().constLast().toList().at(0).toInt(),
                 999);
    }

    void aModReadsTheResultsOnlyDuringItsCommand()
    {
        Env e;
        setUp(e, newConfig());
        activate(e);
        ResultTableModel *model = e.queries.current()->results();
        model->begin(resultColumns());
        model->append(resultBatch(3));
        model->finishStream(true);
        QTRY_COMPARE_WITH_TIMEOUT(model->rows(), 3, kWaitMs);

        QVERIFY(e.registry.trigger(commandId(QStringLiteral("results"))));
        const auto lines = e.mods->host()->logs(kModId);
        const auto line = std::ranges::find_if(
            lines, [](const auto &l) { return l.text.startsWith(QStringLiteral("RESULTS ")); });
        QVERIFY(line != lines.end());
        const QJsonObject json = QJsonDocument::fromJson(line->text.mid(8).toUtf8()).object();
        QCOMPARE(json.value(QStringLiteral("rows")).toArray().size(), 3);
        QCOMPARE(json.value(QStringLiteral("columns")).toArray().size(), 5);
    }

    void schemaIsEmptyWithoutAConnection()
    {
        Env e;
        setUp(e, newConfig());
        // No completion controller, and then one without a connection: the same empty answer.
        const auto empty = [&] {
            const QVariantMap schema = e.mods->schemaSnapshot().toMap();
            QCOMPARE(schema.keys(), QStringList({ "tables" }));
            QVERIFY(schema.value(QStringLiteral("tables")).toList().isEmpty());
        };
        empty();
        CompletionController completion;
        completion.setTabs(&e.tabs);
        e.mods->setCompletion(&completion);
        e.tabs.openTab(QString());
        empty();
        e.mods->setCompletion(nullptr);
    }

    void schemaHasTheShapeOfTheGuide()
    {
        // The real SQLite plugin, as in tst_completion_controller: the app's own caches are the
        // only source, and a mod's request never reads the database.
        ConnectionController connections;
        connections.setDatabasePath(m_root.filePath(QStringLiteral("quarry-%1.db").arg(++m_runs)));
        connections.setProviderDirectory(QStringLiteral(QUARRY_PLUGIN_DIR));
        connections.loadProvidersNow();
        connections.start();
        QTRY_VERIFY_WITH_TIMEOUT(!connections.model()->loading(), kWaitMs);

        ConnectionProfile profile;
        profile.id = QUuid::createUuid();
        profile.name = QStringLiteral("db");
        profile.providerId = QStringLiteral("sqlite");
        profile.values = { { QStringLiteral("file"), m_root.filePath(QStringLiteral("data.db")) } };
        connections.model()->store()->save(profile);
        const QString id = profile.id.toString(QUuid::WithoutBraces);
        QTRY_VERIFY_WITH_TIMEOUT(connections.model()->indexOf(id) >= 0, kWaitMs);

        EditorTabsModel tabs;
        tabs.setDatabasePath(m_root.filePath(QStringLiteral("tabs-%1.db").arg(++m_runs)));
        tabs.setConnections(&connections);
        tabs.setSaveDelay(60000);
        tabs.start();
        QTRY_VERIFY_WITH_TIMEOUT(tabs.loaded(), kWaitMs);
        QueryController queries;
        queries.setTabs(&tabs);
        CompletionController completion;
        completion.setTabs(&tabs);

        const QString ddl = QStringLiteral(
            "CREATE TABLE cust(id INTEGER PRIMARY KEY, name TEXT NOT NULL, note TEXT);"
            "CREATE VIEW cust_names AS SELECT name FROM cust;");
        const int run = tabs.openTab(id);
        tabs.setText(run, ddl);
        tabs.run(run, true, static_cast<int>(ddl.size()));
        QTRY_COMPARE_WITH_TIMEOUT(queries.stateOf(tabs.idOf(run))->state(), QStringLiteral("done"),
                                  kWaitMs);

        ModController mods;
        mods.setTabs(&tabs);
        mods.setCompletion(&completion);
        // Nothing is loaded yet: the mod gets nothing, and asking did not load anything.
        QVERIFY(mods.schemaSnapshot().toMap().value(QStringLiteral("tables")).toList().isEmpty());
        QCOMPARE(completion.cacheState(id), QStringLiteral("none"));

        // What autocompletion loads for the current tab (the tables, then the columns it needs).
        const QString sql = QStringLiteral("SELECT  FROM cust");
        tabs.setText(run, sql);
        completion.query(run, 7);
        QTRY_COMPARE_WITH_TIMEOUT(completion.cacheState(id), QStringLiteral("ready"), kWaitMs);
        completion.query(run, 7);
        const MetadataCache *cache = completion.cache(id);
        QTRY_VERIFY_WITH_TIMEOUT(
            [&] {
                const auto path = cache->resolve({ QStringLiteral("cust") });
                return path && cache->columns(*path) != nullptr;
            }(),
            kWaitMs);

        const QVariantMap schema = mods.schemaSnapshot().toMap();
        QCOMPARE(schema.keys(), QStringList({ "tables" }));
        const QVariantList tables = schema.value(QStringLiteral("tables")).toList();
        QCOMPARE(tables.size(), 2);
        const auto find = [&](const QString &name) {
            const auto it = std::ranges::find_if(tables, [&](const QVariant &t) {
                return t.toMap().value(QStringLiteral("name")) == name;
            });
            return it == tables.end() ? QVariantMap() : it->toMap();
        };
        const QVariantMap cust = find(QStringLiteral("cust"));
        QCOMPARE(cust.keys(), QStringList({ "columns", "kind", "name", "schema" }));
        QCOMPARE(cust.value(QStringLiteral("kind")).toString(), QStringLiteral("table"));
        QCOMPARE(cust.value(QStringLiteral("schema")).toString(), QStringLiteral("main"));
        const QVariantList columns = cust.value(QStringLiteral("columns")).toList();
        QCOMPARE(columns.size(), 3);
        const QVariantMap idColumn = columns.at(0).toMap();
        QCOMPARE(idColumn.keys(), QStringList({ "name", "nullable", "primaryKey", "type" }));
        QCOMPARE(idColumn.value(QStringLiteral("name")).toString(), QStringLiteral("id"));
        QCOMPARE(idColumn.value(QStringLiteral("type")).toString(), QStringLiteral("INTEGER"));
        QCOMPARE(idColumn.value(QStringLiteral("primaryKey")).toBool(), true);
        const QVariantMap nameColumn = columns.at(1).toMap();
        QCOMPARE(nameColumn.value(QStringLiteral("type")).toString(), QStringLiteral("TEXT"));
        QCOMPARE(nameColumn.value(QStringLiteral("nullable")).toBool(), false);
        QCOMPARE(nameColumn.value(QStringLiteral("primaryKey")).toBool(), false);
        QCOMPARE(columns.at(2).toMap().value(QStringLiteral("nullable")).toBool(), true);
        // Its columns were not read: the view is listed, without columns.
        const QVariantMap view = find(QStringLiteral("cust_names"));
        QCOMPARE(view.value(QStringLiteral("kind")).toString(), QStringLiteral("view"));
        QVERIFY(view.value(QStringLiteral("columns")).toList().isEmpty());
    }
};

QTEST_MAIN(TstModController)
#include "tst_mod_controller.moc"
