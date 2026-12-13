#include "quarry/mods/mod_permission.h"

#include <QCoreApplication>

namespace quarry::mods {

QString modPermissionId(ModPermission permission)
{
    switch (permission) {
    case ModPermission::SchemaRead:
        return QStringLiteral("schema.read");
    case ModPermission::ResultsRead:
        return QStringLiteral("results.read");
    case ModPermission::UiCommand:
        return QStringLiteral("ui.command");
    case ModPermission::UiNotify:
        return QStringLiteral("ui.notify");
    case ModPermission::QueryPropose:
        return QStringLiteral("query.propose");
    case ModPermission::UiPanel:
        return QStringLiteral("ui.panel");
    case ModPermission::UiMenu:
        return QStringLiteral("ui.menu");
    case ModPermission::UiTheme:
        return QStringLiteral("ui.theme");
    case ModPermission::UiShortcut:
        return QStringLiteral("ui.shortcut");
    case ModPermission::ClipboardWrite:
        return QStringLiteral("clipboard.write");
    }
    return {};
}

std::optional<ModPermission> modPermissionFromId(QStringView id)
{
    for (ModPermission permission : allModPermissions()) {
        if (modPermissionId(permission) == id) {
            return permission;
        }
    }
    return std::nullopt;
}

QString modPermissionDescription(ModPermission permission)
{
    switch (permission) {
    case ModPermission::SchemaRead:
        return QCoreApplication::translate("ModPermission", "Read the names of tables and columns");
    case ModPermission::ResultsRead:
        return QCoreApplication::translate(
            "ModPermission",
            "Read the rows of the current result when you run one of its commands");
    case ModPermission::UiCommand:
        return QCoreApplication::translate("ModPermission", "Add commands to the command palette");
    case ModPermission::UiNotify:
        return QCoreApplication::translate("ModPermission", "Show short messages");
    case ModPermission::QueryPropose:
        return QCoreApplication::translate(
            "ModPermission", "Suggest SQL for the editor (it never runs without you)");
    case ModPermission::UiPanel:
        return QCoreApplication::translate(
            "ModPermission",
            "Show its own panels (QML code that runs with the same access as Quarry itself)");
    case ModPermission::UiMenu:
        return QCoreApplication::translate("ModPermission", "Add actions to context menus");
    case ModPermission::UiTheme:
        return QCoreApplication::translate("ModPermission", "Add colour themes");
    case ModPermission::UiShortcut:
        return QCoreApplication::translate("ModPermission",
                                           "Assign keyboard shortcuts to its commands");
    case ModPermission::ClipboardWrite:
        return QCoreApplication::translate(
            "ModPermission", "Copy text to the clipboard when you run one of its commands");
    }
    return {};
}

bool modPermissionExposesData(ModPermission permission)
{
    // A panel's QML runs with the app's own rights, so it can reach anything the user can.
    return permission == ModPermission::ResultsRead || permission == ModPermission::UiPanel;
}

QList<ModPermission> allModPermissions()
{
    return { ModPermission::SchemaRead,    ModPermission::ResultsRead,  ModPermission::UiCommand,
             ModPermission::UiNotify,      ModPermission::QueryPropose, ModPermission::UiPanel,
             ModPermission::UiMenu,        ModPermission::UiTheme,      ModPermission::UiShortcut,
             ModPermission::ClipboardWrite };
}

} // namespace quarry::mods
