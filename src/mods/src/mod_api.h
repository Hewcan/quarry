#pragma once

#include "quarry/mods/mod_permission.h"

#include <QJSValue>
#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariant>
#include <QVariantMap>

#include <functional>

namespace quarry::mods {

// What the host lends to one mod. The mod never sees this object: a JS wrapper (mod_host.cpp)
// closes over it and exposes only frozen functions, so slots like deleteLater() stay out of reach.
struct ModApiHooks
{
    std::function<QVariant()> schema;
    std::function<QVariant()> results;
    std::function<void(const QString &)> notify;
    std::function<void(const QString &)> propose;
    std::function<void(const QString &id, const QString &title, const QJSValue &callback)>
        registerCommand;
    // Extension points (API v1). Arguments are already validated by ModApi.
    std::function<void(const QString &id, const QString &title, const QString &qmlFile)>
        registerPanel;
    std::function<void(const QString &id, const QString &title, const QString &target,
                       const QJSValue &callback)>
        registerContextAction;
    std::function<void(const QString &id, const QString &name, const QVariantMap &tokens)>
        registerTheme;
    std::function<bool(const QString &commandId)> hasCommand;
    std::function<void(const QString &commandId, const QString &sequence)> registerShortcut;
    std::function<bool()> userInvoked; // true only while a human-triggered command runs
    // API v2. `log` takes an already-validated level ("info", "warn" or "error").
    std::function<void(const QString &level, const QString &text)> log;
    std::function<void(const QString &)> copyText;
};

// Where a context-menu action can appear.
[[nodiscard]] QStringList modContextTargets(); // "schema", "editor", "results"

class ModApi : public QObject
{
    Q_OBJECT
public:
    ModApi(QList<ModPermission> granted, ModApiHooks hooks, QObject *parent = nullptr);

    Q_INVOKABLE QJSValue schema();
    Q_INVOKABLE QJSValue results();
    Q_INVOKABLE void notify(const QString &text);
    Q_INVOKABLE void propose(const QString &sql);
    // No permission: a mod may always write to its own log. Unknown levels count as "info".
    Q_INVOKABLE void log(const QString &level, const QString &message);
    Q_INVOKABLE void copyText(const QString &text);
    Q_INVOKABLE void registerCommand(const QString &id, const QString &title,
                                     const QJSValue &callback);
    Q_INVOKABLE void registerPanel(const QString &id, const QString &title, const QString &qmlFile);
    Q_INVOKABLE void registerContextAction(const QString &id, const QString &title,
                                           const QString &target, const QJSValue &callback);
    Q_INVOKABLE void registerTheme(const QString &id, const QString &name,
                                   const QVariantMap &tokens);
    Q_INVOKABLE void registerShortcut(const QString &commandId, const QString &sequence);

private:
    // Throws a JS error in the calling mod and returns false when `permission` was not granted.
    bool require(ModPermission permission);
    void deny(const QString &message);

    QList<ModPermission> m_granted;
    ModApiHooks m_hooks;
};

} // namespace quarry::mods
