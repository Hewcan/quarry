#include "quarry/mods/mod_permission.h"

#include <QCoreApplication>

namespace quarry::mods {

QString modPermissionId(ModPermission permission) {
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
    }
    return {};
}

std::optional<ModPermission> modPermissionFromId(QStringView id) {
    for (ModPermission permission : allModPermissions()) {
        if (modPermissionId(permission) == id) {
            return permission;
        }
    }
    return std::nullopt;
}

QString modPermissionDescription(ModPermission permission) {
    switch (permission) {
    case ModPermission::SchemaRead:
        return QCoreApplication::translate("ModPermission",
                                           "Read the names of tables and columns");
    case ModPermission::ResultsRead:
        return QCoreApplication::translate(
            "ModPermission", "Read the rows of the current result when you run one of its commands");
    case ModPermission::UiCommand:
        return QCoreApplication::translate("ModPermission", "Add commands to the command palette");
    case ModPermission::UiNotify:
        return QCoreApplication::translate("ModPermission", "Show short messages");
    case ModPermission::QueryPropose:
        return QCoreApplication::translate(
            "ModPermission", "Suggest SQL for the editor (it never runs without you)");
    }
    return {};
}

bool modPermissionExposesData(ModPermission permission) {
    return permission == ModPermission::ResultsRead;
}

QList<ModPermission> allModPermissions() {
    return {ModPermission::SchemaRead, ModPermission::ResultsRead, ModPermission::UiCommand,
            ModPermission::UiNotify, ModPermission::QueryPropose};
}

} // namespace quarry::mods
