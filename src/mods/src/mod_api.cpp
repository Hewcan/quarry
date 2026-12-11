#include "mod_api.h"

#include <QJSEngine>

#include <utility>

namespace quarry::mods {

namespace {
constexpr qsizetype kMaxCommandIdLength = 64;
constexpr qsizetype kMaxTextLength = 1 << 20;
} // namespace

ModApi::ModApi(QList<ModPermission> granted, ModApiHooks hooks, QObject *parent)
    : QObject(parent)
    , m_granted(std::move(granted))
    , m_hooks(std::move(hooks))
{ }

void ModApi::deny(const QString &message)
{
    if (QJSEngine *engine = qjsEngine(this)) {
        engine->throwError(message);
    }
}

bool ModApi::require(ModPermission permission)
{
    if (m_granted.contains(permission)) {
        return true;
    }
    deny(QStringLiteral("Permission denied: this mod was not granted '%1'")
             .arg(modPermissionId(permission)));
    return false;
}

QJSValue ModApi::schema()
{
    if (!require(ModPermission::SchemaRead) || !m_hooks.schema) {
        return QJSValue(QJSValue::UndefinedValue);
    }
    return qjsEngine(this)->toScriptValue(m_hooks.schema());
}

QJSValue ModApi::results()
{
    if (!require(ModPermission::ResultsRead)) {
        return QJSValue(QJSValue::UndefinedValue);
    }
    // A result is user data: it only flows to a mod while the user is running one of its commands.
    if (!m_hooks.userInvoked || !m_hooks.userInvoked()) {
        deny(QStringLiteral("Results are only available while the user runs one of this mod's "
                            "commands"));
        return QJSValue(QJSValue::UndefinedValue);
    }
    if (!m_hooks.results) {
        return QJSValue(QJSValue::NullValue);
    }
    return qjsEngine(this)->toScriptValue(m_hooks.results());
}

void ModApi::notify(const QString &text)
{
    if (require(ModPermission::UiNotify) && m_hooks.notify) {
        m_hooks.notify(text.left(kMaxTextLength));
    }
}

void ModApi::propose(const QString &sql)
{
    if (!require(ModPermission::QueryPropose)) {
        return;
    }
    // Only a suggestion for the user to review: nothing here can reach a session.
    if (!m_hooks.userInvoked || !m_hooks.userInvoked()) {
        deny(QStringLiteral("SQL can only be proposed while the user runs one of this mod's "
                            "commands"));
        return;
    }
    if (m_hooks.propose) {
        m_hooks.propose(sql.left(kMaxTextLength));
    }
}

void ModApi::registerCommand(const QString &id, const QString &title, const QJSValue &callback)
{
    if (!require(ModPermission::UiCommand)) {
        return;
    }
    if (id.isEmpty() || id.size() > kMaxCommandIdLength || title.trimmed().isEmpty()
        || !callback.isCallable()) {
        deny(QStringLiteral("registerCommand needs an id, a title and a function"));
        return;
    }
    if (m_hooks.registerCommand) {
        m_hooks.registerCommand(id, title, callback);
    }
}

} // namespace quarry::mods
