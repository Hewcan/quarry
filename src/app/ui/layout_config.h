#pragma once

#include "command_registry.h"
#include "layout_document.h"
#include "theme_manager.h"

#include <QFileSystemWatcher>
#include <QHash>
#include <QObject>
#include <QStringList>
#include <QTimer>
#include <QVariantMap>
#include <QtQml/qqmlregistration.h>

namespace quarry::ui {

// QML singleton `LayoutConfig`: the layout file (`layout.toml` in ~/.config/quarry/), read off
// the UI thread and applied again each time it is saved. A file with an error is rejected as a
// whole: the last valid layout stays and `error` says what is wrong and where.
//
// Applying means: shortcuts and theme settings are set here (they live in C++ singletons);
// everything else is handed to QML in applyRequested(), with only the keys the file sets.
class LayoutConfig : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

    Q_PROPERTY(QString filePath READ filePath NOTIFY filePathChanged FINAL)
    // Empty when the file is fine or absent; else "layout.toml:3: ..." in plain language.
    Q_PROPERTY(QString error READ error NOTIFY errorChanged FINAL)
    Q_PROPERTY(bool hasError READ hasError NOTIFY errorChanged FINAL)
    // Valid layout, but something in it does nothing (a command id that does not exist).
    Q_PROPERTY(QStringList warnings READ warnings NOTIFY warningsChanged FINAL)
    // True unless the file says otherwise.
    Q_PROPERTY(bool showTabCloseButtons READ showTabCloseButtons NOTIFY layoutChanged FINAL)

public:
    explicit LayoutConfig(QObject *parent = nullptr);

    // Where the file lives: $QUARRY_CONFIG_DIR, else ~/.config/quarry. Call before start().
    void setConfigDir(const QString &dir);
    QString configDir() const { return m_dir; }
    QString filePath() const;
    QString error() const { return m_error; }
    bool hasError() const { return !m_error.isEmpty(); }
    QStringList warnings() const { return m_warnings; }
    bool showTabCloseButtons() const { return m_current.showTabCloseButtons.value_or(true); }
    const LayoutDocument &current() const { return m_current; }

    // The singletons the layout writes to. Not owned; both outlive the window.
    Q_INVOKABLE void attach(quarry::ui::CommandRegistry *commands, quarry::ui::ThemeManager *theme);
    // First read and file watching. Idempotent.
    Q_INVOKABLE void start();
    // Reads the file now (still off the UI thread); reloaded() says how it went.
    Q_INVOKABLE void reload();
    // Writes the default layout if there is no file yet, so there is something to edit.
    Q_INVOKABLE void createDefaultFile();
    Q_INVOKABLE void dismissError();

signals:
    void filePathChanged();
    void errorChanged();
    void warningsChanged();
    void layoutChanged();
    // The keys the file sets (sidebarVisible, sidebarWidth, resultsVisible, resultsHeight,
    // aiChatWidth, recordWidth, showTabCloseButtons).
    void applyRequested(const QVariantMap &values);
    // After every read: whether the file was accepted (a missing file counts as accepted).
    void reloaded(bool ok);
    void defaultFileCreated(bool ok);

private:
    struct ReadResult
    {
        bool exists = false;
        QString ioError;
        LayoutParseResult parsed;
    };

    void scheduleReload();
    void readNow();
    void handleRead(quint64 generation, const ReadResult &result);
    void watch();
    void applyShortcuts();
    void applyTheme();
    void setError(const QString &error);
    void setWarnings(const QStringList &warnings);

    QString m_dir;
    bool m_started = false;
    quint64 m_generation = 0;
    LayoutDocument m_current;
    QString m_error;
    QStringList m_warnings;

    CommandRegistry *m_commands = nullptr;
    ThemeManager *m_theme = nullptr;
    // Shortcut and alternate a command had before the layout touched it.
    QHash<QString, QPair<QString, QString>> m_originalShortcuts;

    QFileSystemWatcher m_watcher;
    QTimer m_debounce;
};

} // namespace quarry::ui
