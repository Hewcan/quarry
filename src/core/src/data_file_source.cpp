#include "data_file_source.h"

#include <QFile>
#include <QFileInfo>
#include <QSet>
#include <QStringDecoder>

#include <algorithm>
#include <cmath>

namespace quarry {

namespace {

constexpr qint64 kChunkBytes = qint64(64) * 1024;

Error openError(const QFile &file)
{
    return dataFileError(file.error() == QFileDevice::PermissionsError ? ErrorKind::Permission
                                                                       : ErrorKind::NotFound,
                         DataFileText::tr("The file cannot be opened."), file.errorString());
}

// UTF-16 with a byte order mark and valid UTF-8 are read as such, anything else as Latin-1.
Result<CsvEncoding> detectEncoding(QFile &file, const std::atomic_bool *cancel)
{
    QStringDecoder decoder(QStringConverter::Utf8);
    bool first = true;
    for (;;) {
        if (cancel && cancel->load())
            return Unexpected { dataFileError(ErrorKind::Cancelled,
                                              DataFileText::tr("The operation was cancelled.")) };
        const QByteArray bytes = file.read(kChunkBytes);
        if (bytes.isEmpty())
            break;
        if (first && (bytes.startsWith("\xff\xfe") || bytes.startsWith("\xfe\xff")))
            return CsvEncoding::Auto;
        first = false;
        const QString text = decoder.decode(bytes);
        Q_UNUSED(text)
        if (decoder.hasError())
            return CsvEncoding::Latin1;
    }
    // A sequence cut off at the very end only shows when something follows it.
    const QString end = decoder.decode(QByteArrayView("\n"));
    Q_UNUSED(end)
    return decoder.hasError() ? CsvEncoding::Latin1 : CsvEncoding::Auto;
}

// The most frequent of , ; and tab outside quotes in the first record.
QChar detectDelimiter(const QString &text)
{
    const QChar candidates[] = { u',', u';', u'\t' };
    int counts[3] = {};
    bool inQuotes = false;
    bool fieldStart = true;
    bool any = false;
    for (qsizetype i = 0; i < text.size(); ++i) {
        const QChar c = text.at(i);
        if (inQuotes) {
            if (c == u'"') {
                if (i + 1 < text.size() && text.at(i + 1) == u'"')
                    ++i;
                else
                    inQuotes = false;
            }
            continue;
        }
        if (c == u'\n' || c == u'\r') {
            if (any)
                break;
            continue;
        }
        if (c == QChar::ByteOrderMark && !any)
            continue;
        any = true;
        if (c == u'"' && fieldStart) {
            inQuotes = true;
            fieldStart = false;
            continue;
        }
        fieldStart = false;
        for (int k = 0; k < 3; ++k) {
            if (c == candidates[k]) {
                ++counts[k];
                fieldStart = true;
            }
        }
    }
    const auto best = std::max_element(counts, counts + 3) - counts;
    return candidates[best];
}

ValueKind kindOf(const QString &text)
{
    const qsizetype size = text.size();
    qsizetype i = 0;
    const auto digit
        = [&](qsizetype at) { return at < size && text.at(at) >= u'0' && text.at(at) <= u'9'; };
    const auto digits = [&] {
        const qsizetype from = i;
        while (digit(i))
            ++i;
        return i > from;
    };
    if (i < size && text.at(i) == u'-')
        ++i;
    if (i < size && text.at(i) == u'0' && digit(i + 1))
        return ValueKind::Text; // "007" is a code, not a number
    if (!digits())
        return ValueKind::Text;
    bool real = false;
    if (i < size && text.at(i) == u'.') {
        ++i;
        real = true;
        if (!digits())
            return ValueKind::Text;
    }
    if (i < size && (text.at(i) == u'e' || text.at(i) == u'E')) {
        ++i;
        real = true;
        if (i < size && (text.at(i) == u'+' || text.at(i) == u'-'))
            ++i;
        if (!digits())
            return ValueKind::Text;
    }
    if (i != size)
        return ValueKind::Text;
    bool ok = false;
    if (!real) {
        text.toLongLong(&ok);
        return ok ? ValueKind::Integer : ValueKind::Text;
    }
    const double value = text.toDouble(&ok);
    return ok && std::isfinite(value) ? ValueKind::Real : ValueKind::Text;
}

} // namespace

Result<std::unique_ptr<DataFileSource>> DataFileSource::open(const QString &filePath,
                                                             const std::atomic_bool *cancel)
{
    if (!isDataFile(filePath))
        return Unexpected { dataFileError(
            ErrorKind::Unsupported,
            DataFileText::tr("Only CSV, TSV and XLSX files can be imported."), filePath) };
    std::unique_ptr<DataFileSource> source(new DataFileSource);
    source->m_filePath = filePath;
    const QString suffix = QFileInfo(filePath).suffix().toLower();
    if (suffix == u"xlsx") {
        auto xlsx = XlsxReader::open(filePath, cancel);
        if (!xlsx)
            return Unexpected { xlsx.error() };
        source->m_xlsx = std::move(xlsx).value();
        return source;
    }
    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly))
        return Unexpected { openError(file) };
    const Result<CsvEncoding> encoding = detectEncoding(file, cancel);
    if (!encoding)
        return Unexpected { encoding.error() };
    source->m_format.encoding = encoding.value();
    source->m_format.delimiter = u'\t';
    if (suffix == u"csv") {
        if (!file.seek(0))
            return Unexpected { openError(file) };
        const QByteArray head = file.read(kChunkBytes);
        QStringDecoder decoder(
            head.startsWith("\xff\xfe") || head.startsWith("\xfe\xff") ? QStringConverter::Utf16
                : encoding.value() == CsvEncoding::Latin1              ? QStringConverter::Latin1
                                                                       : QStringConverter::Utf8);
        const QString text = decoder.decode(head);
        source->m_format.delimiter = detectDelimiter(text);
    }
    return source;
}

QStringList DataFileSource::sheets() const
{
    return m_xlsx ? m_xlsx->sheetNames() : QStringList { QString() };
}

Result<void> DataFileSource::readRows(const QString &sheet, const DataRowHandler &handler)
{
    if (m_xlsx)
        return m_xlsx->readSheet(sheet, handler);
    QFile file(m_filePath);
    if (!file.open(QIODevice::ReadOnly))
        return fail(openError(file));
    CsvReader reader(file, m_format);
    QStringList fields;
    bool first = true;
    for (;;) {
        const Result<bool> r = reader.readRecord(fields);
        if (!r)
            return fail(r.error());
        if (!r.value())
            return {};
        // Latin-1 decoding keeps a UTF-8 byte order mark as three characters.
        if (first && m_format.encoding == CsvEncoding::Latin1
            && fields.first().startsWith(u"\u00ef\u00bb\u00bf"))
            fields.first().remove(0, 3);
        first = false;
        if (!handler(fields, reader.recordLine()))
            return {};
    }
}

Error extraFieldsError(qint64 line)
{
    return dataFileError(
        ErrorKind::Syntax,
        DataFileText::tr("Line %1 has more values than the header has columns.").arg(line));
}

Result<TableScan> scanTable(DataFileSource &source, const QString &sheet, int typeRows,
                            bool keepRows, const std::atomic_bool *cancel)
{
    TableScan scan;
    Error error;
    bool failed = false;
    qint64 rows = 0;
    const bool fixed = source.fixedWidth();
    const Result<void> read = source.readRows(sheet, [&](const QStringList &fields, qint64 line) {
        if (cancel && cancel->load())
            return false;
        if (!scan.hasHeader) {
            scan.hasHeader = true;
            scan.header = fields;
            scan.width = static_cast<int>(fields.size());
            return !(fixed && typeRows == 0);
        }
        qsizetype used = fields.size();
        while (used > 0 && fields.at(used - 1).isEmpty())
            --used;
        if (used > scan.width) {
            if (fixed) {
                error = extraFieldsError(line);
                failed = true;
                return false;
            }
            scan.width = static_cast<int>(used);
        }
        if (typeRows >= 0 && rows >= typeRows)
            return !fixed;
        ++rows;
        if (static_cast<size_t>(used) > scan.kinds.size())
            scan.kinds.resize(static_cast<size_t>(used), ValueKind::Empty);
        for (qsizetype c = 0; c < used; ++c) {
            ValueKind &kind = scan.kinds[static_cast<size_t>(c)];
            if (kind != ValueKind::Text && !fields.at(c).isEmpty())
                kind = std::max(kind, kindOf(fields.at(c)));
        }
        if (keepRows)
            scan.preview.push_back(fields);
        return !(fixed && typeRows >= 0 && rows >= typeRows);
    });
    if (!read)
        return Unexpected { read.error() };
    if (failed)
        return Unexpected { error };
    for (QStringList &row : scan.preview)
        row.resize(scan.width);
    return scan;
}

DataColumnType columnType(const TableScan &scan, int column)
{
    const ValueKind kind = static_cast<size_t>(column) < scan.kinds.size()
        ? scan.kinds[static_cast<size_t>(column)]
        : ValueKind::Empty;
    switch (kind) {
    case ValueKind::Integer:
        return DataColumnType::Integer;
    case ValueKind::Real:
        return DataColumnType::Real;
    case ValueKind::Empty:
    case ValueKind::Text:
        break;
    }
    return DataColumnType::Text;
}

QStringList columnNames(const QStringList &header, int width)
{
    QStringList names;
    QSet<QString> used;
    names.reserve(width);
    for (int i = 0; i < width; ++i) {
        QString base = i < header.size() ? header.at(i) : QString();
        base.remove(QChar(u'\0'));
        base = base.trimmed();
        if (base.isEmpty())
            base = QStringLiteral("column_%1").arg(i + 1);
        QString name = base;
        for (int n = 2; used.contains(name.toCaseFolded()); ++n)
            name = QStringLiteral("%1_%2").arg(base).arg(n);
        used.insert(name.toCaseFolded());
        names << name;
    }
    return names;
}

} // namespace quarry
