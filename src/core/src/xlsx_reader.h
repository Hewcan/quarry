#pragma once

#include "data_file_text.h"

#include <QFile>
#include <QHash>

#include <atomic>
#include <memory>
#include <vector>

namespace quarry {

// Read-only, streaming XLSX reader. The file is untrusted: every offset and size is checked and
// decompressed data is capped. Blocking; not thread-safe.
// shortcut: no ZIP64 (parts over 4 GiB or more than 65535 entries), add it if such a workbook shows
// up.
class XlsxReader
{
public:
    // `cancel` (optional, must outlive the reader) aborts any long parse with ErrorKind::Cancelled.
    static Result<std::unique_ptr<XlsxReader>> open(const QString &filePath,
                                                    const std::atomic_bool *cancel = nullptr);

    QStringList sheetNames() const;
    // Rows come as wide as their last non-empty cell; rows without any value are not reported.
    Result<void> readSheet(const QString &name, const DataRowHandler &handler);

    struct ZipEntry
    {
        quint32 offset = 0;
        quint32 compressedSize = 0;
        quint32 size = 0;
        quint32 crc = 0;
        quint16 method = 0;
        quint16 flags = 0;
    };

private:
    enum class Style : uint8_t { Plain, Date, DateTime, Time };

    struct Sheet
    {
        QString name;
        QString part;
    };

    explicit XlsxReader(const std::atomic_bool *cancel)
        : m_cancel(cancel)
    { }

    Result<void> load(const QString &filePath);
    Result<void> readDirectory();
    Result<void> readWorkbook();
    Result<void> readSharedStrings(const QString &part);
    Result<void> readStyles(const QString &part);
    QString dateText(const QString &value, Style style) const;

    const std::atomic_bool *m_cancel;
    QFile m_file;
    QHash<QString, ZipEntry> m_entries;
    std::vector<Sheet> m_sheets;
    std::vector<QString> m_strings;
    std::vector<Style> m_styles; // by the `s` attribute of a cell
    bool m_date1904 = false;
};

} // namespace quarry
