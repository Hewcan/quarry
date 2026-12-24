#pragma once

#include <quarry/data_file_import.h>

#include <QAbstractListModel>
#include <QString>
#include <QtQml/qqmlregistration.h>

#include <vector>

namespace quarry::ui {

// The tables found in the chosen data files (one per CSV/TSV file or sheet): what the user ticks
// and renames before importing. No disk access: DataImportController fills it.
class DataImportTablesModel : public QAbstractListModel
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Owned by DataImportController")

    Q_PROPERTY(int count READ count NOTIFY selectionChanged FINAL)
    Q_PROPERTY(int includedCount READ includedCount NOTIFY selectionChanged FINAL)
    // Something is ticked and every ticked table has a name.
    Q_PROPERTY(bool ready READ ready NOTIFY selectionChanged FINAL)

public:
    enum Role {
        IncludeRole = Qt::UserRole + 1,
        TableNameRole,
        SourceRole, // file name, plus the sheet name
        ColumnsTextRole, // "name (type), ..."
        PreviewColumnsRole, // columns of the preview grid
        PreviewCellsRole, // header then rows, row after row
        PreviewTextRole, // the same, for the screen reader
    };

    struct Entry
    {
        QString filePath;
        quarry::DataFileTable table;
        QString name;
        bool include = true;
    };

    explicit DataImportTablesModel(QObject *parent = nullptr);

    void setEntries(std::vector<Entry> entries);
    std::vector<quarry::DataImportTable> selection() const;

    Q_INVOKABLE void setIncluded(int row, bool include);
    Q_INVOKABLE void setTableName(int row, const QString &name);

    int count() const { return static_cast<int>(m_entries.size()); }
    int includedCount() const;
    bool ready() const;

    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

signals:
    void selectionChanged();

private:
    std::vector<Entry> m_entries;
};

} // namespace quarry::ui
