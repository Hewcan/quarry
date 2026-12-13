#include "ui/command_registry.h"
#include "ui/layout_document.h"
#include "ui/mod_controller.h"
#include "ui/theme_manager.h"

#include <QDir>
#include <QSettings>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

using namespace quarry::ui;

namespace {

void copyTree(const QString &from, const QString &to)
{
    QDir().mkpath(to);
    const QDir source(from);
    for (const QFileInfo &entry :
         source.entryInfoList(QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot)) {
        const QString target = to + QLatin1Char('/') + entry.fileName();
        if (entry.isDir())
            copyTree(entry.filePath(), target);
        else
            QVERIFY(QFile::copy(entry.filePath(), target));
    }
}

} // namespace

// The files under examples/ are what the authoring guide tells people to copy: the app itself has
// to accept them.
class TstExampleAssets : public QObject
{
    Q_OBJECT

    QTemporaryDir m_root;
    QTemporaryDir m_settings;

private slots:
    void initTestCase()
    {
        QVERIFY(m_root.isValid());
        QVERIFY(m_settings.isValid());
        QCoreApplication::setOrganizationName(QStringLiteral("QuarryTest"));
        QCoreApplication::setApplicationName(QStringLiteral("tst_example_assets"));
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, m_settings.path());
    }

    void exampleLayoutsAreValid()
    {
        const QDir dir(QStringLiteral(QUARRY_SOURCE_DIR "/examples/layouts"));
        const QStringList files = dir.entryList({ QStringLiteral("*.toml") }, QDir::Files);
        QVERIFY(!files.isEmpty());
        for (const QString &name : files) {
            QFile file(dir.filePath(name));
            QVERIFY(file.open(QIODevice::ReadOnly));
            const LayoutParseResult result = parseLayout(QString::fromUtf8(file.readAll()));
            QVERIFY2(
                result.ok(),
                qPrintable(
                    QStringLiteral("%1:%2: %3").arg(name).arg(result.errorLine).arg(result.error)));
        }
    }

    void theDuskThemeIsAcceptedByTheApp()
    {
        const QString config = m_root.filePath(QStringLiteral("config"));
        const QString id = QStringLiteral("example.dusk-theme");
        copyTree(QStringLiteral(QUARRY_SOURCE_DIR "/examples/mods/") + id,
                 config + QStringLiteral("/mods/") + id);

        CommandRegistry registry;
        ThemeManager theme;
        theme.setSystemStateOverride({});
        ModController mods;
        mods.setConfigDirectory(config);
        mods.attach(&registry, &theme);
        mods.start();
        QTRY_VERIFY_WITH_TIMEOUT(mods.ready(), 20000);

        QSignalSpy asked(&mods, &ModController::permissionRequested);
        mods.activate(id);
        QCOMPARE(asked.count(), 1);
        mods.confirmActivation(id);
        QCOMPARE(mods.host()->state(id), quarry::mods::ModState::Active);

        const QString command = QStringLiteral("theme.mod.%1.dusk").arg(id);
        QVERIFY(registry.find(command) != nullptr);
        QVERIFY(registry.trigger(command));
        QVERIFY2(theme.hasCustomTokens(), "the app refused the Dusk theme");
        QCOMPARE(theme.bgCanvas(), QColor(QStringLiteral("#1b1d2a")));
        QCOMPARE(theme.accent(), QColor(QStringLiteral("#8aa4ff")));
        QVERIFY(ThemeManager::contrastRatio(theme.fgDefault(), theme.bgCanvas()) >= 4.5);
        QVERIFY(ThemeManager::contrastRatio(theme.fgOnAccent(), theme.accent()) >= 4.5);
    }
};

QTEST_MAIN(TstExampleAssets)
#include "tst_example_assets.moc"
