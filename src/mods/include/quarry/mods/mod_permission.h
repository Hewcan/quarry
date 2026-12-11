#pragma once

#include <QList>
#include <QString>
#include <QStringView>

#include <optional>

namespace quarry::mods {

// What a mod may ask for in its manifest. Nothing is granted by default: every API call checks the
// permission the user accepted before the mod was activated (ARCHITECTURE §6.15).
enum class ModPermission {
    SchemaRead,   // table and column names (metadata only, never rows)
    ResultsRead,  // the current result set, only while the user runs one of the mod's commands
    UiCommand,    // register commands in the command palette
    UiNotify,     // show short messages
    QueryPropose, // hand SQL text to the editor for the user to review; never runs it
};

[[nodiscard]] QString modPermissionId(ModPermission permission);
[[nodiscard]] std::optional<ModPermission> modPermissionFromId(QStringView id);
// Plain-language, translatable text shown before activation.
[[nodiscard]] QString modPermissionDescription(ModPermission permission);
// True when the permission exposes user data (results) rather than only structure or UI.
[[nodiscard]] bool modPermissionExposesData(ModPermission permission);
[[nodiscard]] QList<ModPermission> allModPermissions();

} // namespace quarry::mods
