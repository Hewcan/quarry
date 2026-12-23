#pragma once

#include <quarry/connection_profile.h>
#include <quarry/result.h>

#include <QList>
#include <QString>

namespace quarry {

// One connection read from DBeaver, translated to a Quarry profile.
struct ImportedConnection
{
    // id is null; values use the keys of the provider's connection fields (and SshTunnelConfig).
    // providerId is empty when Quarry has no engine for it: it cannot be imported.
    ConnectionProfile profile;
    QString sourceDriver; // DBeaver's "provider/driver", for the unsupported ones
    QString password; // "" = none saved
    QString sshSecret; // SSH password or key passphrase, by the auth of the tunnel
};

struct DBeaverImport
{
    QList<ImportedConnection> connections; // sorted by name
    // credentials-config.json is there but could not be read (DBeaver master password, or
    // damaged): the connections come without passwords.
    bool passwordsUnreadable = false;
};

// Reads data-sources.json and the credentials-config.json beside it. Blocking: not for the UI
// thread.
Result<DBeaverImport> readDBeaverConnections(const QString &dataSourcesPath);

// data-sources.json of DBeaver's default workspace and project on this system (it may not exist).
QString defaultDBeaverDataSourcesPath();

} // namespace quarry
