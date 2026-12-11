#include "layout_config.h"

#include "command.h"
#include "command_registry.h"
#include "theme_manager.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QPointer>
#include <QSaveFile>
#include <QThreadPool>

namespace quarry::ui {

namespace {

constexpr auto kFileName = "layout.toml";
constexpr int kDebounceMs = 150; // editors write a save in several steps

QString defaultDir()
{
    const QString fromEnv = qEnvironmentVariable("QUARRY_CONFIG_DIR");
    if (!fromEnv.isEmpty())
        return QDir::cleanPath(fromEnv);
    return QDir::homePath() + QLatin1String("/.config/quarry");
}

} // namespace

LayoutConfig::LayoutConfig(QObject *parent)
    : QObject(parent)
    , m_dir(defaultDir())
{
    m_debounce.setSingleShot(true);
    m_debounce.setInterval(kDebounceMs);
    connect(&m_debounce, &QTimer::timeout, this, &LayoutConfig::readNow);
    // Editors that save by replacing the file drop it from the watch list, hence watch() again.
    connect(&m_watcher, &QFileSystemWatcher::fileChanged, this, &LayoutConfig::scheduleReload);
    connect(&m_watcher, &QFileSystemWatcher::directoryChanged, this, &LayoutConfig::scheduleReload);
}

void LayoutConfig::setConfigDir(const QString &dir)
{
    m_dir = QDir::cleanPath(dir);
    emit filePathChanged();
}

QString LayoutConfig::filePath() const
{
    return m_dir + QLatin1Char('/') + QLatin1String(kFileName);
}

void LayoutConfig::attach(CommandRegistry *commands, ThemeManager *theme)
{
    if (m_commands)
        disconnect(m_commands, nullptr, this, nullptr);
    m_commands = commands;
    m_theme = theme;
    if (m_commands)
        connect(m_commands, &CommandRegistry::commandsChanged, this, &LayoutConfig::applyShortcuts);
    applyShortcuts();
}

void LayoutConfig::start()
{
    if (m_started)
        return;
    m_started = true;
    readNow();
}

void LayoutConfig::reload()
{
    m_started = true;
    readNow();
}

void LayoutConfig::scheduleReload()
{
    m_debounce.start();
}

void LayoutConfig::readNow()
{
    const quint64 generation = ++m_generation;
    const QString dir = m_dir;
    const QString path = filePath();
    QPointer<LayoutConfig> self(this);
    QThreadPool::globalInstance()->start([self, generation, dir, path] {
        ReadResult result;
        // Created so the watcher has a directory to watch before the first file exists.
        QDir().mkpath(dir);
        QFile file(path);
        result.exists = file.exists();
        if (result.exists) {
            if (file.open(QIODevice::ReadOnly | QIODevice::Text))
                result.parsed = parseLayout(QString::fromUtf8(file.readAll()));
            else
                result.ioError = file.errorString();
        }
        if (!self)
            return;
        QMetaObject::invokeMethod(
            self.data(),
            [self, generation, result] {
                if (self)
                    self->handleRead(generation, result);
            },
            Qt::QueuedConnection);
    });
}

void LayoutConfig::handleRead(quint64 generation, const ReadResult &result)
{
    watch();
    if (generation != m_generation)
        return; // a newer read is on its way

    if (!result.ioError.isEmpty()) {
        setError(tr("Could not read the layout file: %1").arg(result.ioError));
        emit reloaded(false);
        return;
    }
    if (result.exists && !result.parsed.ok()) {
        const QString where = result.parsed.errorLine > 0
            ? QStringLiteral("%1:%2: ").arg(QLatin1String(kFileName)).arg(result.parsed.errorLine)
            : QStringLiteral("%1: ").arg(QLatin1String(kFileName));
        setError(where + result.parsed.error);
        emit reloaded(false);
        return;
    }

    // Without a file the app runs on its own defaults: an empty document.
    m_current = result.exists ? result.parsed.document : LayoutDocument {};
    setError(QString());
    applyShortcuts();
    applyTheme();
    emit layoutChanged();
    emit applyRequested(m_current.toMap());
    emit reloaded(true);
}

void LayoutConfig::watch()
{
    const QStringList watched = m_watcher.files() + m_watcher.directories();
    if (QFileInfo::exists(m_dir) && !watched.contains(m_dir))
        m_watcher.addPath(m_dir);
    if (QFileInfo::exists(filePath()) && !watched.contains(filePath()))
        m_watcher.addPath(filePath());
}

void LayoutConfig::applyShortcuts()
{
    if (!m_commands)
        return;
    QStringList unknown;
    for (auto it = m_current.shortcuts.cbegin(); it != m_current.shortcuts.cend(); ++it) {
        Command *c = m_commands->find(it.key());
        if (!c) {
            unknown << it.key();
            continue;
        }
        if (!m_originalShortcuts.contains(it.key()))
            m_originalShortcuts.insert(it.key(), { c->shortcut(), c->alternateShortcut() });
        c->setShortcut(it.value());
        c->setAlternateShortcut(QString());
    }
    // Commands the layout let go of get their own shortcuts back.
    for (auto it = m_originalShortcuts.begin(); it != m_originalShortcuts.end();) {
        if (m_current.shortcuts.contains(it.key())) {
            ++it;
            continue;
        }
        if (Command *c = m_commands->find(it.key())) {
            c->setShortcut(it.value().first);
            c->setAlternateShortcut(it.value().second);
        }
        it = m_originalShortcuts.erase(it);
    }
    QStringList warnings;
    for (const QString &id : std::as_const(unknown))
        warnings << tr("Shortcut for \"%1\" ignored: there is no such command.").arg(id);
    setWarnings(warnings);
}

void LayoutConfig::applyTheme()
{
    if (!m_theme)
        return;
    const LayoutDocument &d = m_current;
    if (d.themeMode) {
        static const QHash<QString, ThemeManager::Mode> modes {
            { QStringLiteral("system"), ThemeManager::Mode::System },
            { QStringLiteral("light"), ThemeManager::Mode::Light },
            { QStringLiteral("dark"), ThemeManager::Mode::Dark },
            { QStringLiteral("high-contrast"), ThemeManager::Mode::HighContrast },
        };
        m_theme->setMode(modes.value(*d.themeMode, ThemeManager::Mode::System));
    }
    if (d.density)
        m_theme->setDensity(*d.density == QLatin1String("comfortable")
                                ? ThemeManager::Density::Comfortable
                                : ThemeManager::Density::Compact);
    if (d.animations) {
        m_theme->setAnimations(*d.animations == QLatin1String("on") ? ThemeManager::Animations::On
                                   : *d.animations == QLatin1String("off")
                                   ? ThemeManager::Animations::Off
                                   : ThemeManager::Animations::System);
    }
    if (d.zoom)
        m_theme->setZoom(*d.zoom);
}

// NOLINTBEGIN(clang-analyzer-cplusplus.NewDelete): QPointer false positive
void LayoutConfig::createDefaultFile()
{
    const QString dir = m_dir;
    const QString path = filePath();
    QPointer<LayoutConfig> self(this);
    QThreadPool::globalInstance()->start([self, dir, path] {
        bool ok = true;
        if (!QFileInfo::exists(path)) {
            QDir().mkpath(dir);
            QSaveFile file(path);
            ok = file.open(QIODevice::WriteOnly | QIODevice::Text)
                && file.write(defaultLayoutText().toUtf8()) >= 0 && file.commit();
        }
        if (!self)
            return;
        QMetaObject::invokeMethod(
            self.data(),
            [self, ok] {
                if (!self)
                    return;
                emit self->defaultFileCreated(ok);
                self->readNow();
            },
            Qt::QueuedConnection);
    });
}
// NOLINTEND(clang-analyzer-cplusplus.NewDelete)

void LayoutConfig::dismissError()
{
    setError(QString());
}

void LayoutConfig::setError(const QString &error)
{
    if (error == m_error)
        return;
    m_error = error;
    emit errorChanged();
}

void LayoutConfig::setWarnings(const QStringList &warnings)
{
    if (warnings == m_warnings)
        return;
    m_warnings = warnings;
    emit warningsChanged();
}

} // namespace quarry::ui
