#pragma once

#include <QAbstractListModel>
#include <QString>
#include <QVariantList>
#include <QVariantMap>
#include <QtQml/qqmlregistration.h>

namespace quarry::ui {

// One list of the table editor's form (its columns, its indexes or its foreign keys): each row is a
// map the delegate reads as `entry` and edits with set(). TableEditorController fills it and knows
// the keys; a row object survives the edits, so the field being typed in keeps its focus.
class TableDraftModel : public QAbstractListModel
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Owned by TableEditorController")

    Q_PROPERTY(int count READ count NOTIFY changed FINAL)

public:
    enum Role { EntryRole = Qt::UserRole + 1 };

    explicit TableDraftModel(QObject *parent = nullptr);

    int count() const { return static_cast<int>(m_rows.size()); }
    const QVariantList &rows() const { return m_rows; }
    void reset(QVariantList rows);
    void append(const QVariantMap &row);

    Q_INVOKABLE void set(int row, const QString &key, const QVariant &value);
    Q_INVOKABLE void remove(int row);

    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

signals:
    void changed();

private:
    QVariantList m_rows;
};

} // namespace quarry::ui
