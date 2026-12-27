#include "data_import_tables_model.h"

#include <QFileInfo>
#include <QStringList>

#include <algorithm>

namespace quarry::ui {

namespace {

// The preview is a taste of the file, not a grid: wide or long content is cut.
constexpr int kPreviewColumns = 6;
constexpr int kListedColumns = 30;
constexpr int kCellChars = 80;

QString typeName(DataColumnType type)
{
    switch (type) {
    case DataColumnType::Integer:
        return DataImportTablesModel::tr("whole number");
    case DataColumnType::Real:
        return DataImportTablesModel::tr("decimal number");
    case DataColumnType::Text:
        break;
    }
    return DataImportTablesModel::tr("text");
}

QString columnsText(const DataFileTable &table)
{
    const int total = static_cast<int>(table.columns.size());
    QStringList parts;
    for (int c = 0; c < std::min(total, kListedColumns); ++c) {
        const DataFileColumn &column = table.columns[static_cast<size_t>(c)];
        parts << QStringLiteral("%1 (%2)").arg(column.name, typeName(column.type));
    }
    QString text = parts.join(QStringLiteral(", "));
    if (total > kListedColumns)
        text
            = DataImportTablesModel::tr("%1 and %n more column(s)", nullptr, total - kListedColumns)
                  .arg(text);
    return text;
}

int previewColumns(const DataFileTable &table)
{
    return std::min(static_cast<int>(table.columns.size()), kPreviewColumns);
}

QString cut(const QString &text)
{
    return text.size() > kCellChars ? text.left(kCellChars) + QChar(0x2026) : text;
}

QStringList previewCells(const DataFileTable &table)
{
    const int width = previewColumns(table);
    QStringList cells;
    for (int c = 0; c < width; ++c)
        cells << cut(table.columns[static_cast<size_t>(c)].name);
    for (const QStringList &row : table.previewRows) {
        for (int c = 0; c < width; ++c)
            cells << cut(row.value(c));
    }
    return cells;
}

} // namespace

DataImportTablesModel::DataImportTablesModel(QObject *parent)
    : QAbstractListModel(parent)
{ }

void DataImportTablesModel::setEntries(std::vector<Entry> entries)
{
    beginResetModel();
    m_entries = std::move(entries);
    endResetModel();
    emit selectionChanged();
}

std::vector<DataImportTable> DataImportTablesModel::selection() const
{
    std::vector<DataImportTable> out;
    for (const Entry &e : m_entries) {
        if (e.include)
            out.push_back({ e.filePath, e.table.sheet, e.name.trimmed() });
    }
    return out;
}

void DataImportTablesModel::setIncluded(int row, bool include)
{
    if (row < 0 || row >= count() || m_entries[static_cast<size_t>(row)].include == include)
        return;
    m_entries[static_cast<size_t>(row)].include = include;
    emit dataChanged(index(row), index(row), { IncludeRole });
    emit selectionChanged();
}

void DataImportTablesModel::setTableName(int row, const QString &name)
{
    if (row < 0 || row >= count() || m_entries[static_cast<size_t>(row)].name == name)
        return;
    m_entries[static_cast<size_t>(row)].name = name;
    emit dataChanged(index(row), index(row), { TableNameRole });
    emit selectionChanged();
}

int DataImportTablesModel::includedCount() const
{
    return static_cast<int>(std::ranges::count_if(m_entries, &Entry::include));
}

bool DataImportTablesModel::ready() const
{
    return includedCount() > 0 && std::ranges::all_of(m_entries, [](const Entry &e) {
               return !e.include || !e.name.trimmed().isEmpty();
           });
}

int DataImportTablesModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : count();
}

QVariant DataImportTablesModel::data(const QModelIndex &index, int role) const
{
    if (!checkIndex(index, CheckIndexOption::IndexIsValid | CheckIndexOption::ParentIsInvalid))
        return {};
    const Entry &e = m_entries[static_cast<size_t>(index.row())];
    switch (role) {
    case IncludeRole:
        return e.include;
    case TableNameRole:
        return e.name;
    case SourceRole: {
        const QString file = QFileInfo(e.filePath).fileName();
        return e.table.sheet.isEmpty() ? file : tr("%1, sheet %2").arg(file, e.table.sheet);
    }
    case ColumnsTextRole:
        return columnsText(e.table);
    case PreviewColumnsRole:
        return previewColumns(e.table);
    case PreviewCellsRole:
        return previewCells(e.table);
    case PreviewTextRole: {
        const int width = previewColumns(e.table);
        const QStringList cells = previewCells(e.table);
        QStringList lines;
        for (qsizetype i = width; width > 0 && i < cells.size(); i += width)
            lines << cells.mid(i, width).join(QStringLiteral(", "));
        return lines.join(QStringLiteral("; "));
    }
    default:
        return {};
    }
}

QHash<int, QByteArray> DataImportTablesModel::roleNames() const
{
    return {
        { IncludeRole, "include" },
        { TableNameRole, "tableName" },
        { SourceRole, "source" },
        { ColumnsTextRole, "columnsText" },
        { PreviewColumnsRole, "previewColumns" },
        { PreviewCellsRole, "previewCells" },
        { PreviewTextRole, "previewText" },
    };
}

} // namespace quarry::ui
