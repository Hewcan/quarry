#pragma once

#include <QAbstractListModel>
#include <QString>
#include <QVariantList>
#include <QtQml/qqmlregistration.h>

#include <vector>

namespace quarry::ui {

class ResultTableModel;

// What one statement of a run left behind: its rows, or the message or error it ended with.
struct ResultSet
{
    enum class Kind { Rows, Message, Error, Cancelled };

    Kind kind = Kind::Rows;
    int number = 0; // of the statement in the script, from 1
    QString title; // the kind of error
    QString text;
    QString detail;
    int line = 0; // 0 = no position
    int column = 0;
    ResultTableModel *model = nullptr; // Rows only, not owned here
    QString sql; // Rows only: what "Run the query again" of an export runs
    QVariantList parameters;
};

// The result tabs of one editor tab, in the order the statements ran (UX.md "Ejecucion").
class ResultSetsModel : public QAbstractListModel
{
    Q_OBJECT
    QML_ANONYMOUS

    Q_PROPERTY(int count READ count NOTIFY countChanged FINAL)

public:
    enum Role {
        KindRole = Qt::UserRole + 1, // "rows" | "message" | "error" | "cancelled"
        NumberRole,
    };

    using QAbstractListModel::QAbstractListModel;

    int count() const { return static_cast<int>(m_sets.size()); }
    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    static QString kindName(ResultSet::Kind kind);
    const ResultSet *at(int row) const;
    int append(ResultSet set); // its row
    void remove(int row);
    void clear();

signals:
    void countChanged();

private:
    std::vector<ResultSet> m_sets;
};

} // namespace quarry::ui
