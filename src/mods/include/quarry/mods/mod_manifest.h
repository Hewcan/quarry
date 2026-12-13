#pragma once

#include "quarry/mods/mod_permission.h"

#include <QByteArray>
#include <QList>
#include <QString>

namespace quarry::mods {

// Version of the public mod API (docs/MODS.md). Bump kModApiVersion on any change a mod written for
// the previous version could notice; raise kMinModApiVersion when the old one is dropped.
inline constexpr int kModApiVersion = 2; // v2: quarry.log, console.*, quarry.copyText
inline constexpr int kMinModApiVersion = 1;

// A mod's `mod.json`. Reading it never runs the mod's code.
struct ModManifest
{
    QString id; // [a-z0-9][a-z0-9._-]{0,63}
    QString name;
    QString version;
    int apiVersion = kModApiVersion; // `apiVersion` in mod.json; absent means the current one
    QString description;
    QString mainFile; // relative to `directory`, inside it
    QString directory; // absolute
    QList<ModPermission> permissions; // no duplicates

    [[nodiscard]] bool requests(ModPermission permission) const
    {
        return permissions.contains(permission);
    }
};

struct ModManifestParse
{
    ModManifest manifest;
    QString error; // empty on success, plain language

    [[nodiscard]] bool ok() const { return error.isEmpty(); }
};

[[nodiscard]] ModManifestParse parseModManifest(const QByteArray &json, const QString &directory);

} // namespace quarry::mods
