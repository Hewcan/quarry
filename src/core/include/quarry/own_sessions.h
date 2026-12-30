#pragma once

#include <quarry/provider_api.h>

#include <QString>

#include <memory>

namespace quarry {

// The server sessions that this instance of the app has open, so that the session manager (H32)
// can refuse to end them. Thread safe.

// `connection`, noting the session it reports in ServerInfo while it is open.
std::unique_ptr<IConnection> trackOwnSession(const QString &providerId,
                                             std::unique_ptr<IConnection> connection);

// Whether that session of a list is one of those. `start` tells apart equal ids (another server, a
// reused id); when either side does not know it, the id alone decides: refusing too much is safe.
bool isOwnSession(const QString &providerId, const QString &id, const QString &start);

} // namespace quarry
