#pragma once

#include "quarry/mods/mod_permission.h"

#include <QByteArray>
#include <QList>
#include <QString>

namespace quarry::mods {

// A mod's `mod.json`. Reading it never runs the mod's code.
struct ModManifest {
    QString id; // [a-z0-9][a-z0-9._-]{0,63}
    QString name;
    QString version;
    QString description;
    QString mainFile;                 // relative to `directory`, inside it
    QString directory;                // absolute
    QList<ModPermission> permissions; // no duplicates

    [[nodiscard]] bool requests(ModPermission permission) const {
        return permissions.contains(permission);
    }
};

struct ModManifestParse {
    ModManifest manifest;
    QString error; // empty on success, plain language

    [[nodiscard]] bool ok() const { return error.isEmpty(); }
};

[[nodiscard]] ModManifestParse parseModManifest(const QByteArray& json, const QString& directory);

} // namespace quarry::mods
