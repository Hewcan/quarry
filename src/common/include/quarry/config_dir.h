#pragma once

// Where Quarry keeps the files a person edits by hand: layout.toml, AGENTS.md and the mods folder.
// Header-only and Qt6::Core only, so the app and the command-line tools resolve it the same way.

#include <QDir>
#include <QString>

namespace quarry {

// $QUARRY_CONFIG_DIR, else ~/.config/quarry (the same path on every platform on purpose: it is the
// one the docs tell people to open).
[[nodiscard]] inline QString configDir()
{
    const QString fromEnv = qEnvironmentVariable("QUARRY_CONFIG_DIR");
    if (!fromEnv.isEmpty()) {
        return QDir::cleanPath(fromEnv);
    }
    return QDir::homePath() + QLatin1String("/.config/quarry");
}

// Every folder inside holds one mod (docs/MODS.md).
[[nodiscard]] inline QString modsDir()
{
    return configDir() + QLatin1String("/mods");
}

} // namespace quarry
