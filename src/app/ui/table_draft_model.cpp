#include "table_draft_model.h"

#include <utility>

namespace quarry::ui {

TableDraftModel::TableDraftModel(QObject *parent)
    : QAbstractListModel(parent)
{ }

void TableDraftModel::reset(QVariantList rows)
{
    beginResetModel();
    m_rows = std::move(rows);
    endResetModel();
    emit changed();
}

void TableDraftModel::append(const QVariantMap &row)
{
    beginInsertRows({}, count(), count());
    m_rows.append(row);
    endInsertRows();
    emit changed();
}

void TableDraftModel::set(int row, const QString &key, const QVariant &value)
{
    if (row < 0 || row >= count())
        return;
    QVariantMap entry = m_rows.at(row).toMap();
    if (entry.value(key) == value)
        return;
    entry.insert(key, value);
    m_rows[row] = entry;
    emit dataChanged(index(row), index(row), { EntryRole });
    emit changed();
}

void TableDraftModel::remove(int row)
{
    if (row < 0 || row >= count())
        return;
    beginRemoveRows({}, row, row);
    m_rows.removeAt(row);
    endRemoveRows();
    emit changed();
}

int TableDraftModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : count();
}

QVariant TableDraftModel::data(const QModelIndex &index, int role) const
{
    if (role != EntryRole
        || !checkIndex(index, CheckIndexOption::IndexIsValid | CheckIndexOption::ParentIsInvalid))
        return {};
    return m_rows.at(index.row());
}

QHash<int, QByteArray> TableDraftModel::roleNames() const
{
    return { { EntryRole, "entry" } };
}

} // namespace quarry::ui
