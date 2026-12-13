#include "mod_api.h"

#include <QDir>
#include <QJSEngine>
#include <QRegularExpression>
#include <QSet>

#include <utility>

namespace quarry::mods {

namespace {
constexpr qsizetype kMaxCommandIdLength = 64;
constexpr qsizetype kMaxTextLength = 1 << 20;
constexpr qsizetype kMaxLogLength = 4096;
constexpr qsizetype kMaxThemeTokens = 64;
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

void ModApi::log(const QString &level, const QString &message)
{
    if (!m_hooks.log) {
        return;
    }
    const QString normalized = level.toLower();
    const bool known = normalized == QLatin1String("warn") || normalized == QLatin1String("error");
    m_hooks.log(known ? normalized : QStringLiteral("info"), message.left(kMaxLogLength));
}

void ModApi::copyText(const QString &text)
{
    if (!require(ModPermission::ClipboardWrite)) {
        return;
    }
    // Same rule as `propose`: the clipboard only changes because a human ran a command.
    if (!m_hooks.userInvoked || !m_hooks.userInvoked()) {
        deny(QStringLiteral("Text can only be copied while the user runs one of this mod's "
                            "commands"));
        return;
    }
    if (m_hooks.copyText) {
        m_hooks.copyText(text.left(kMaxTextLength));
    }
}

QStringList modContextTargets()
{
    return { QStringLiteral("schema"), QStringLiteral("editor"), QStringLiteral("results") };
}

void ModApi::registerPanel(const QString &id, const QString &title, const QString &qmlFile)
{
    if (!require(ModPermission::UiPanel)) {
        return;
    }
    const QString cleaned = QDir::cleanPath(qmlFile);
    if (id.isEmpty() || id.size() > kMaxCommandIdLength || title.trimmed().isEmpty()
        || cleaned.isEmpty() || QDir::isAbsolutePath(cleaned)
        || cleaned.startsWith(QLatin1String("..")) || cleaned.contains(QLatin1Char(':'))
        || !cleaned.endsWith(QLatin1String(".qml"), Qt::CaseInsensitive)) {
        deny(QStringLiteral("registerPanel needs an id, a title and a relative path to a .qml "
                            "file inside the mod's folder"));
        return;
    }
    if (m_hooks.registerPanel) {
        m_hooks.registerPanel(id, title, cleaned);
    }
}

void ModApi::registerContextAction(const QString &id, const QString &title, const QString &target,
                                   const QJSValue &callback)
{
    if (!require(ModPermission::UiMenu)) {
        return;
    }
    if (id.isEmpty() || id.size() > kMaxCommandIdLength || title.trimmed().isEmpty()
        || !callback.isCallable()) {
        deny(QStringLiteral("registerContextAction needs an id, a title, a target and a function"));
        return;
    }
    if (!modContextTargets().contains(target)) {
        deny(QStringLiteral("Unknown context menu target '%1' (use %2)")
                 .arg(target, modContextTargets().join(QStringLiteral(", "))));
        return;
    }
    if (m_hooks.registerContextAction) {
        m_hooks.registerContextAction(id, title, target, callback);
    }
}

void ModApi::registerTheme(const QString &id, const QString &name, const QVariantMap &tokens)
{
    if (!require(ModPermission::UiTheme)) {
        return;
    }
    static const QRegularExpression tokenName(QStringLiteral("^[A-Za-z][A-Za-z0-9]{0,31}$"));
    static const QRegularExpression color(QStringLiteral("^#[0-9a-fA-F]{6}$"));
    bool valid = !id.isEmpty() && id.size() <= kMaxCommandIdLength && !name.trimmed().isEmpty()
        && !tokens.isEmpty() && tokens.size() <= kMaxThemeTokens;
    for (auto it = tokens.cbegin(); valid && it != tokens.cend(); ++it) {
        valid
            = tokenName.match(it.key()).hasMatch() && color.match(it.value().toString()).hasMatch();
    }
    if (!valid) {
        deny(QStringLiteral("registerTheme needs an id, a name and colour tokens written as "
                            "\"#rrggbb\" (up to 64)"));
        return;
    }
    if (m_hooks.registerTheme) {
        m_hooks.registerTheme(id, name, tokens);
    }
}

void ModApi::registerShortcut(const QString &commandId, const QString &sequence)
{
    if (!require(ModPermission::UiShortcut)) {
        return;
    }
    if (!m_hooks.hasCommand || !m_hooks.hasCommand(commandId)) {
        deny(QStringLiteral("registerShortcut needs the id of a command this mod already "
                            "registered"));
        return;
    }
    // Mod is Ctrl on Windows and Linux and Cmd on macOS, like the app's own shortcuts. A plain
    // letter would steal typing, so it needs Mod or Alt unless it is a function key.
    static const QRegularExpression pattern(
        QStringLiteral("^((?:(?:Mod|Alt|Shift)\\+){0,3})([A-Z0-9]|F(?:[1-9]|1[0-2]))$"));
    const QRegularExpressionMatch match = pattern.match(sequence);
    const QString modifiers = match.hasMatch() ? match.captured(1) : QString();
    // Each modifier at most once ("Mod+Mod+K" is a typo, not a sequence).
    const QStringList parts = modifiers.split(QLatin1Char('+'), Qt::SkipEmptyParts);
    const bool duplicated = QSet<QString>(parts.begin(), parts.end()).size() != parts.size();
    const bool functionKey = match.hasMatch() && match.captured(2).size() > 1;
    const bool safe = modifiers.contains(QLatin1String("Mod+"))
        || modifiers.contains(QLatin1String("Alt+")) || functionKey;
    if (!match.hasMatch() || !safe || duplicated) {
        deny(QStringLiteral("registerShortcut needs a sequence like \"Mod+Shift+K\" (with Mod or "
                            "Alt, or a function key)"));
        return;
    }
    if (m_hooks.registerShortcut) {
        m_hooks.registerShortcut(commandId, sequence);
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
