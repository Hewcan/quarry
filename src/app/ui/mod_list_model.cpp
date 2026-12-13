#include "mod_list_model.h"

#include <quarry/mods/mod_host.h>

#include <algorithm>

namespace quarry::ui {

using quarry::mods::ModHost;
using quarry::mods::ModState;

ModListModel::ModListModel(QObject *parent)
    : QAbstractListModel(parent)
{ }

// NOLINTBEGIN(clang-analyzer-cplusplus.NewDelete): QPointer false positive
void ModListModel::setHost(ModHost *host)
{
    if (m_host)
        disconnect(m_host, nullptr, this, nullptr);
    m_host = host;
    if (m_host)
        connect(m_host, &ModHost::stateChanged, this, &ModListModel::onStateChanged);
    reload();
}
// NOLINTEND(clang-analyzer-cplusplus.NewDelete)

void ModListModel::reload()
{
    const int before = count();
    beginResetModel();
    m_ids.clear();
    if (m_host) {
        auto mods = m_host->mods();
        std::sort(mods.begin(), mods.end(), [](const auto &a, const auto &b) {
            const int byName = a.name.compare(b.name, Qt::CaseInsensitive);
            return byName != 0 ? byName < 0 : a.id < b.id;
        });
        for (const auto &mod : std::as_const(mods))
            m_ids << mod.id;
    }
    endResetModel();
    if (count() != before)
        emit countChanged();
}

void ModListModel::onStateChanged(const QString &modId)
{
    const int row = indexOf(modId);
    if (row >= 0)
        emit dataChanged(index(row), index(row),
                         { StateRole, StateTextRole, ReasonRole, ActiveRole });
}

QString ModListModel::idAt(int row) const
{
    return row >= 0 && row < count() ? m_ids.at(row) : QString();
}

QString ModListModel::nameOf(const QString &modId) const
{
    const auto manifest = m_host ? m_host->manifest(modId) : std::nullopt;
    return manifest ? manifest->name : modId;
}

int ModListModel::indexOf(const QString &modId) const
{
    return static_cast<int>(m_ids.indexOf(modId));
}

int ModListModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : count();
}

QVariant ModListModel::data(const QModelIndex &index, int role) const
{
    if (!m_host || !index.isValid() || index.row() >= count())
        return {};
    const QString &id = m_ids.at(index.row());
    const auto manifest = m_host->manifest(id);
    if (!manifest)
        return {};
    const ModState state = m_host->state(id);
    switch (role) {
    case ModIdRole:
        return id;
    case Qt::DisplayRole:
    case NameRole:
        return manifest->name;
    case VersionRole:
        return manifest->version;
    case DescriptionRole:
        return manifest->description;
    case StateRole:
        return state == ModState::Active  ? QStringLiteral("active")
            : state == ModState::Disabled ? QStringLiteral("disabled")
                                          : QStringLiteral("inactive");
    case StateTextRole:
        return state == ModState::Active  ? tr("Active")
            : state == ModState::Disabled ? tr("Disabled")
                                          : tr("Inactive");
    case ReasonRole:
        return state == ModState::Disabled ? m_host->disabledReason(id) : QString();
    case PermissionsRole: {
        QStringList out;
        for (const auto permission : manifest->permissions)
            out << quarry::mods::modPermissionDescription(permission);
        return out;
    }
    case ActiveRole:
        return state == ModState::Active;
    default:
        return {};
    }
}

QHash<int, QByteArray> ModListModel::roleNames() const
{
    return {
        { ModIdRole, "modId" },     { NameRole, "name" },
        { VersionRole, "version" }, { DescriptionRole, "description" },
        { StateRole, "state" },     { StateTextRole, "stateText" },
        { ReasonRole, "reason" },   { PermissionsRole, "permissions" },
        { ActiveRole, "active" },
    };
}

} // namespace quarry::ui
