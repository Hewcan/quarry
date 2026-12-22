#include "result_sets_model.h"

namespace quarry::ui {

int ResultSetsModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : count();
}

QVariant ResultSetsModel::data(const QModelIndex &index, int role) const
{
    const ResultSet *set = at(index.row());
    if (set == nullptr)
        return {};
    switch (role) {
    case KindRole:
        return kindName(set->kind);
    case NumberRole:
        return set->number;
    default:
        return {};
    }
}

QHash<int, QByteArray> ResultSetsModel::roleNames() const
{
    return { { KindRole, "kind" }, { NumberRole, "number" } };
}

QString ResultSetsModel::kindName(ResultSet::Kind kind)
{
    switch (kind) {
    case ResultSet::Kind::Rows:
        return QStringLiteral("rows");
    case ResultSet::Kind::Message:
        return QStringLiteral("message");
    case ResultSet::Kind::Error:
        return QStringLiteral("error");
    case ResultSet::Kind::Cancelled:
        return QStringLiteral("cancelled");
    }
    return {};
}

const ResultSet *ResultSetsModel::at(int row) const
{
    return row >= 0 && row < count() ? &m_sets[static_cast<std::size_t>(row)] : nullptr;
}

int ResultSetsModel::append(ResultSet set)
{
    const int row = count();
    beginInsertRows({}, row, row);
    m_sets.push_back(std::move(set));
    endInsertRows();
    emit countChanged();
    return row;
}

void ResultSetsModel::remove(int row)
{
    if (at(row) == nullptr)
        return;
    beginRemoveRows({}, row, row);
    m_sets.erase(m_sets.begin() + row);
    endRemoveRows();
    emit countChanged();
}

void ResultSetsModel::clear()
{
    if (m_sets.empty())
        return;
    beginResetModel();
    m_sets.clear();
    endResetModel();
    emit countChanged();
}

} // namespace quarry::ui
