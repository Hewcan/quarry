#include "xlsx_reader.h"

#include <QDate>
#include <QDir>
#include <QIODevice>
#include <QTime>
#include <QXmlStreamReader>
#include <QtEndian>

#include <algorithm>
#include <cmath>
#include <zlib.h>

namespace quarry {

namespace {

constexpr qint64 kChunkBytes = qint64(64) * 1024;
constexpr qint64 kMaxDirectoryBytes = qint64(64) * 1024 * 1024;
constexpr quint32 kMaxPartBytes = 2U * 1024 * 1024 * 1024 - 1;
// Bytes the XML parser may swallow without producing a token: a bigger token is not a spreadsheet.
constexpr qint64 kMaxTokenBytes = qint64(16) * 1024 * 1024;
constexpr int kMaxDepth = 64;
constexpr int kMaxColumns = 16384;
constexpr qsizetype kMaxCellChars = qsizetype(1) << 20;
constexpr size_t kMaxSharedStrings = 5'000'000;
constexpr qint64 kMaxSharedChars = qint64(128) * 1024 * 1024;
constexpr size_t kMaxStyles = 100'000;

Error damaged(const QString &detail)
{
    return dataFileError(ErrorKind::Syntax,
                         DataFileText::tr("The file is damaged or is not a valid XLSX workbook."),
                         detail);
}

Error cancelledError()
{
    return dataFileError(ErrorKind::Cancelled, DataFileText::tr("The operation was cancelled."));
}

// Not inlined: GCC otherwise follows QByteArray's empty buffer into the read and reports a false
// -Warray-bounds. Callers check the size first.
Q_NEVER_INLINE quint16 le16(const QByteArray &data, qsizetype at)
{
    return qFromLittleEndian<quint16>(data.constData() + at);
}

Q_NEVER_INLINE quint32 le32(const QByteArray &data, qsizetype at)
{
    return qFromLittleEndian<quint32>(data.constData() + at);
}

// One ZIP entry, inflated as it is read.
class EntryDevice final : public QIODevice
{
public:
    EntryDevice(QFile &file, const XlsxReader::ZipEntry &entry)
        : m_file(file)
        , m_entry(entry)
    { }

    ~EntryDevice() override
    {
        if (m_inflating)
            inflateEnd(&m_stream);
    }

    Q_DISABLE_COPY_MOVE(EntryDevice)

    bool start(QString &problem)
    {
        if (m_entry.flags & 1) {
            problem = QStringLiteral("encrypted entry");
            return false;
        }
        if (m_entry.method != 0 && m_entry.method != Z_DEFLATED) {
            problem = QStringLiteral("unsupported compression method %1").arg(m_entry.method);
            return false;
        }
        if (m_entry.size > kMaxPartBytes
            || (m_entry.method == 0 && m_entry.size != m_entry.compressedSize)) {
            problem = QStringLiteral("implausible entry size");
            return false;
        }
        if (!m_file.seek(m_entry.offset)) {
            problem = QStringLiteral("entry offset outside the file");
            return false;
        }
        const QByteArray header = m_file.read(30);
        if (header.size() != 30 || le32(header, 0) != 0x04034b50) {
            problem = QStringLiteral("bad local header");
            return false;
        }
        m_next = qint64(m_entry.offset) + 30 + le16(header, 26) + le16(header, 28);
        m_remaining = m_entry.compressedSize;
        if (m_next + m_remaining > m_file.size()) {
            problem = QStringLiteral("entry data outside the file");
            return false;
        }
        if (m_entry.method == Z_DEFLATED) {
            if (inflateInit2(&m_stream, -MAX_WBITS) != Z_OK) {
                problem = QStringLiteral("zlib initialization failed");
                return false;
            }
            m_inflating = true;
        }
        return open(QIODevice::ReadOnly | QIODevice::Unbuffered);
    }

    bool isSequential() const override { return true; }
    const QString &problem() const { return m_problem; }
    qint64 produced() const { return m_produced; }

protected:
    qint64 readData(char *data, qint64 maxSize) override
    {
        if (!m_problem.isEmpty())
            return -1;
        if (m_done || maxSize <= 0)
            return m_done ? -1 : 0;
        const auto wanted = static_cast<uInt>(std::min(maxSize, kChunkBytes));
        qint64 got = 0;
        if (!m_inflating) {
            const QByteArray chunk = take(wanted);
            got = chunk.size();
            std::copy(chunk.cbegin(), chunk.cend(), data);
            m_done = m_remaining == 0;
        } else {
            m_stream.next_out = reinterpret_cast<Bytef *>(data);
            m_stream.avail_out = wanted;
            while (m_stream.avail_out == wanted && !m_done) {
                if (m_stream.avail_in == 0) {
                    m_input = take(kChunkBytes);
                    m_stream.next_in = reinterpret_cast<Bytef *>(m_input.data());
                    m_stream.avail_in = static_cast<uInt>(m_input.size());
                }
                const int rc = inflate(&m_stream, Z_NO_FLUSH);
                if (rc == Z_STREAM_END)
                    m_done = true;
                else if (rc != Z_OK)
                    return broken(QStringLiteral("corrupt or truncated compressed data"));
            }
            got = wanted - m_stream.avail_out;
        }
        if (!m_problem.isEmpty())
            return -1;
        m_crc = static_cast<quint32>(
            crc32(m_crc, reinterpret_cast<const Bytef *>(data), static_cast<uInt>(got)));
        m_produced += got;
        if (m_produced > m_entry.size)
            return broken(QStringLiteral("entry is larger than declared"));
        if (m_done && (m_produced != m_entry.size || m_crc != m_entry.crc))
            return broken(QStringLiteral("entry size or checksum mismatch"));
        return got;
    }

    qint64 writeData(const char *, qint64) override { return -1; }

private:
    qint64 broken(const QString &problem)
    {
        m_problem = problem;
        return -1;
    }

    QByteArray take(qint64 maxSize)
    {
        const qint64 size = std::min(maxSize, m_remaining);
        if (size == 0 || !m_file.seek(m_next))
            return {};
        QByteArray chunk = m_file.read(size);
        if (chunk.size() != size) {
            m_problem = QStringLiteral("cannot read the file: %1").arg(m_file.errorString());
            return {};
        }
        m_next += size;
        m_remaining -= size;
        return chunk;
    }

    QFile &m_file;
    const XlsxReader::ZipEntry m_entry;
    z_stream m_stream {};
    QByteArray m_input;
    QString m_problem;
    qint64 m_next = 0;
    qint64 m_remaining = 0;
    qint64 m_produced = 0;
    quint32 m_crc = 0;
    bool m_inflating = false;
    bool m_done = false;
};

// A part of the package as a token stream with the limits an untrusted document needs.
class XmlPart
{
public:
    XmlPart(QFile &file, const XlsxReader::ZipEntry &entry, const std::atomic_bool *cancel)
        : m_device(file, entry)
        , m_cancel(cancel)
    { }

    bool start()
    {
        QString problem;
        if (!m_device.start(problem)) {
            m_error = damaged(problem);
            return false;
        }
        xml.setDevice(&m_device);
        return true;
    }

    // false at the end of the document or on error (see failed()).
    bool next()
    {
        if (m_failed || xml.atEnd())
            return finish();
        if (m_cancel && (++m_tokens % 1024) == 0 && m_cancel->load())
            return abort(cancelledError());
        const auto token = xml.readNext();
        if (xml.hasError())
            return finish();
        if (m_device.produced() - m_consumed > kMaxTokenBytes)
            return abort(damaged(QStringLiteral("oversized XML token")));
        m_consumed = m_device.produced();
        if (token == QXmlStreamReader::DTD)
            return abort(damaged(QStringLiteral("DTD not allowed")));
        if (token == QXmlStreamReader::StartElement && ++m_depth > kMaxDepth)
            return abort(damaged(QStringLiteral("XML nested too deeply")));
        if (token == QXmlStreamReader::EndElement)
            --m_depth;
        return true;
    }

    bool abort(Error error)
    {
        m_failed = true;
        m_error = std::move(error);
        return false;
    }

    bool failed() const { return m_failed; }
    const Error &error() const { return m_error; }

    QXmlStreamReader xml;

private:
    bool finish()
    {
        if (!m_failed && (xml.hasError() || !m_device.problem().isEmpty()))
            abort(damaged(m_device.problem().isEmpty() ? xml.errorString() : m_device.problem()));
        return false;
    }

    EntryDevice m_device;
    const std::atomic_bool *m_cancel;
    Error m_error;
    qint64 m_consumed = 0;
    quint64 m_tokens = 0;
    int m_depth = 0;
    bool m_failed = false;
};

// Elapsed formats ([h]:mm) are durations, not dates, and stay numbers.
bool classifyFormat(const QString &code, bool &date, bool &time)
{
    date = false;
    time = false;
    bool month = false;
    for (qsizetype i = 0; i < code.size(); ++i) {
        const QChar c = code.at(i).toLower();
        if (c == u';')
            break;
        if (c == u'"') {
            i = code.indexOf(u'"', i + 1);
            if (i < 0)
                break;
        } else if (c == u'\\' || c == u'_' || c == u'*') {
            ++i;
        } else if (c == u'[') {
            const qsizetype end = code.indexOf(u']', i + 1);
            if (end < 0)
                break;
            const QString inside = code.mid(i + 1, end - i - 1).toLower();
            if (!inside.isEmpty() && QStringView(u"hms").contains(inside.at(0))
                && inside.count(inside.at(0)) == inside.size())
                return false;
            i = end;
        } else if (c == u'y' || c == u'd') {
            date = true;
        } else if (c == u'h' || c == u's') {
            time = true;
        } else if (c == u'm') {
            month = true;
        }
    }
    if (month && !time)
        date = true;
    return date || time;
}

// "C3" -> 2. -1 when there are no leading letters or the column is beyond the XLSX limit.
int columnIndex(QStringView ref)
{
    int column = 0;
    for (const QChar c : ref) {
        if (c < u'A' || c > u'Z')
            break;
        column = column * 26 + (c.unicode() - u'A' + 1);
        if (column > kMaxColumns)
            return -1;
    }
    return column - 1;
}

bool isTrue(QStringView value)
{
    return value == u"1" || value == u"true" || value == u"on";
}

} // namespace

Result<std::unique_ptr<XlsxReader>> XlsxReader::open(const QString &filePath,
                                                     const std::atomic_bool *cancel)
{
    std::unique_ptr<XlsxReader> reader(new XlsxReader(cancel));
    const Result<void> loaded = reader->load(filePath);
    if (!loaded)
        return Unexpected { loaded.error() };
    return reader;
}

Result<void> XlsxReader::load(const QString &filePath)
{
    m_file.setFileName(filePath);
    if (!m_file.open(QIODevice::ReadOnly))
        return fail(
            dataFileError(m_file.error() == QFileDevice::PermissionsError ? ErrorKind::Permission
                                                                          : ErrorKind::NotFound,
                          DataFileText::tr("The file cannot be opened."), m_file.errorString()));
    if (const Result<void> r = readDirectory(); !r)
        return r;
    return readWorkbook();
}

Result<void> XlsxReader::readDirectory()
{
    // End of central directory: 22 bytes plus a comment of at most 65535.
    const qint64 size = m_file.size();
    const qint64 tailSize = std::min<qint64>(size, 22 + 65535);
    if (size < 22 || !m_file.seek(size - tailSize))
        return fail(damaged(QStringLiteral("not a ZIP file")));
    const QByteArray tail = m_file.read(tailSize);
    qsizetype end = -1;
    for (qsizetype i = tail.size() - 22; i >= 0; --i) {
        if (le32(tail, i) == 0x06054b50 && i + 22 + le16(tail, i + 20) <= tail.size()) {
            end = i;
            break;
        }
    }
    if (end < 0)
        return fail(damaged(QStringLiteral("not a ZIP file (password-protected workbook?)")));
    const int count = le16(tail, end + 10);
    const qint64 length = le32(tail, end + 12);
    const qint64 offset = le32(tail, end + 16);
    if (length > kMaxDirectoryBytes || offset + length > size - tailSize + end
        || !m_file.seek(offset))
        return fail(damaged(QStringLiteral("bad central directory")));
    const QByteArray directory = m_file.read(length);
    if (directory.size() != length)
        return fail(damaged(QStringLiteral("truncated central directory")));

    qsizetype at = 0;
    for (int i = 0; i < count; ++i) {
        if (at + 46 > directory.size() || le32(directory, at) != 0x02014b50)
            return fail(damaged(QStringLiteral("bad central directory entry")));
        ZipEntry entry;
        entry.flags = le16(directory, at + 8);
        entry.method = le16(directory, at + 10);
        entry.crc = le32(directory, at + 16);
        entry.compressedSize = le32(directory, at + 20);
        entry.size = le32(directory, at + 24);
        entry.offset = le32(directory, at + 42);
        const qsizetype nameLength = le16(directory, at + 28);
        const qsizetype next
            = at + 46 + nameLength + le16(directory, at + 30) + le16(directory, at + 32);
        if (next > directory.size())
            return fail(damaged(QStringLiteral("bad central directory entry")));
        m_entries.insert(QString::fromUtf8(directory.mid(at + 46, nameLength)), entry);
        at = next;
    }
    return {};
}

Result<void> XlsxReader::readWorkbook()
{
    const auto entry = [&](const QString &part) -> const ZipEntry * {
        const auto it = m_entries.constFind(part);
        return it == m_entries.constEnd() ? nullptr : &it.value();
    };
    const ZipEntry *workbook = entry(QStringLiteral("xl/workbook.xml"));
    const ZipEntry *rels = entry(QStringLiteral("xl/_rels/workbook.xml.rels"));
    if (!workbook || !rels)
        return fail(damaged(QStringLiteral("workbook parts are missing")));

    QHash<QString, QString> sheetParts; // relationship id -> part
    QString stringsPart = QStringLiteral("xl/sharedStrings.xml");
    QString stylesPart = QStringLiteral("xl/styles.xml");
    {
        XmlPart part(m_file, *rels, m_cancel);
        if (!part.start())
            return fail(part.error());
        while (part.next()) {
            if (!part.xml.isStartElement() || part.xml.name() != u"Relationship")
                continue;
            const auto attributes = part.xml.attributes();
            const QString type = attributes.value(u"Type").toString();
            QString target = attributes.value(u"Target").toString();
            target = target.startsWith(u'/') ? target.mid(1) : QStringLiteral("xl/") + target;
            target = QDir::cleanPath(target);
            if (type.endsWith(u"/worksheet"))
                sheetParts.insert(attributes.value(u"Id").toString(), target);
            else if (type.endsWith(u"/sharedStrings"))
                stringsPart = target;
            else if (type.endsWith(u"/styles"))
                stylesPart = target;
        }
        if (part.failed())
            return fail(part.error());
    }
    {
        XmlPart part(m_file, *workbook, m_cancel);
        if (!part.start())
            return fail(part.error());
        while (part.next()) {
            if (!part.xml.isStartElement())
                continue;
            const auto attributes = part.xml.attributes();
            if (part.xml.name() == u"workbookPr") {
                m_date1904 = isTrue(attributes.value(u"date1904"));
            } else if (part.xml.name() == u"sheet") {
                QString id;
                for (const QXmlStreamAttribute &a : attributes)
                    if (a.name() == u"id" && !a.prefix().isEmpty())
                        id = a.value().toString();
                // Chart sheets have another relationship type and are left out.
                if (sheetParts.contains(id))
                    m_sheets.push_back(
                        { attributes.value(u"name").toString(), sheetParts.value(id) });
                if (m_sheets.size() > size_t(m_entries.size()))
                    return fail(damaged(QStringLiteral("more sheets than parts")));
            }
        }
        if (part.failed())
            return fail(part.error());
    }
    if (const Result<void> r = readSharedStrings(stringsPart); !r)
        return r;
    return readStyles(stylesPart);
}

Result<void> XlsxReader::readSharedStrings(const QString &name)
{
    const auto it = m_entries.constFind(name);
    if (it == m_entries.constEnd())
        return {};
    XmlPart part(m_file, it.value(), m_cancel);
    if (!part.start())
        return fail(part.error());
    QString text;
    bool inText = false;
    int phonetic = 0;
    qint64 total = 0;
    while (part.next()) {
        const QStringView element = part.xml.name();
        if (part.xml.isStartElement()) {
            if (element == u"si")
                text.clear();
            else if (element == u"rPh")
                ++phonetic;
            else if (element == u"t")
                inText = phonetic == 0;
        } else if (part.xml.isCharacters() && inText) {
            text += part.xml.text();
            if (text.size() > kMaxCellChars)
                part.abort(damaged(QStringLiteral("cell text too long")));
        } else if (part.xml.isEndElement()) {
            if (element == u"t") {
                inText = false;
            } else if (element == u"rPh") {
                --phonetic;
            } else if (element == u"si") {
                total += text.size();
                if (m_strings.size() >= kMaxSharedStrings || total > kMaxSharedChars)
                    part.abort(dataFileError(
                        ErrorKind::Unsupported,
                        DataFileText::tr("The workbook has too much text to be imported."),
                        QStringLiteral("shared strings limit")));
                else
                    m_strings.push_back(text);
            }
        }
    }
    if (part.failed())
        return fail(part.error());
    return {};
}

Result<void> XlsxReader::readStyles(const QString &name)
{
    const auto it = m_entries.constFind(name);
    if (it == m_entries.constEnd())
        return {};
    XmlPart part(m_file, it.value(), m_cancel);
    if (!part.start())
        return fail(part.error());
    QHash<int, QString> codes;
    std::vector<int> formats;
    bool inCellXfs = false;
    while (part.next()) {
        const QStringView element = part.xml.name();
        if (part.xml.isStartElement()) {
            const auto attributes = part.xml.attributes();
            if (element == u"numFmt" && codes.size() < qsizetype(kMaxStyles)) {
                codes.insert(attributes.value(u"numFmtId").toInt(),
                             attributes.value(u"formatCode").toString());
            } else if (element == u"cellXfs") {
                inCellXfs = true;
            } else if (element == u"xf" && inCellXfs && formats.size() < kMaxStyles) {
                formats.push_back(attributes.value(u"numFmtId").toInt());
            }
        } else if (part.xml.isEndElement() && element == u"cellXfs") {
            inCellXfs = false;
        }
    }
    if (part.failed())
        return fail(part.error());

    m_styles.reserve(formats.size());
    for (const int id : formats) {
        Style style = Style::Plain;
        const auto code = codes.constFind(id);
        if (code != codes.constEnd()) {
            bool date = false;
            bool time = false;
            if (classifyFormat(code.value(), date, time))
                style = date ? (time ? Style::DateTime : Style::Date) : Style::Time;
        } else if (id == 22) {
            style = Style::DateTime;
        } else if ((id >= 14 && id <= 17) || (id >= 27 && id <= 36) || (id >= 50 && id <= 58)) {
            style = Style::Date;
        } else if ((id >= 18 && id <= 21) || id == 45 || id == 47) {
            style = Style::Time;
        }
        m_styles.push_back(style);
    }
    return {};
}

// The value itself when it is not a representable date.
QString XlsxReader::dateText(const QString &value, Style style) const
{
    bool ok = false;
    const double serial = value.toDouble(&ok);
    if (!ok || !(serial >= 0 && serial < 2958466))
        return value;
    constexpr qint64 kDayMs = 86'400'000;
    const qint64 total = std::llround(serial * double(kDayMs));
    const qint64 days = total / kDayMs;
    const QTime time = QTime::fromMSecsSinceStartOfDay(int(total % kDayMs));
    const QString clock = time.toString(time.msec() != 0 ? QStringLiteral("HH:mm:ss.zzz")
                                                         : QStringLiteral("HH:mm:ss"));
    if (style == Style::Time && days == 0)
        return clock;
    QDate date;
    if (m_date1904) {
        date = QDate(1904, 1, 1).addDays(days);
    } else {
        if (days == 60) // 1900-02-29, which Excel has and the calendar does not
            return value;
        date = QDate(1899, 12, days < 60 ? 31 : 30).addDays(days);
    }
    if (!date.isValid() || date.year() > 9999)
        return value;
    const QString day = date.toString(Qt::ISODate);
    if (style == Style::Date && total % kDayMs == 0)
        return day;
    return day + u' ' + clock;
}

QStringList XlsxReader::sheetNames() const
{
    QStringList names;
    for (const Sheet &sheet : m_sheets)
        names << sheet.name;
    return names;
}

Result<void> XlsxReader::readSheet(const QString &name, const DataRowHandler &handler)
{
    const auto sheet = std::find_if(m_sheets.cbegin(), m_sheets.cend(),
                                    [&](const Sheet &s) { return s.name == name; });
    if (sheet == m_sheets.cend())
        return fail(dataFileError(ErrorKind::NotFound,
                                  DataFileText::tr("The sheet \"%1\" does not exist.").arg(name)));
    const auto it = m_entries.constFind(sheet->part);
    if (it == m_entries.constEnd())
        return fail(damaged(QStringLiteral("missing part %1").arg(sheet->part)));
    XmlPart part(m_file, it.value(), m_cancel);
    if (!part.start())
        return fail(part.error());

    QStringList row;
    qint64 line = 0;
    int column = -1;
    QString type;
    QString value;
    int style = 0;
    bool inCell = false;
    bool inValue = false;
    bool inInline = false;
    int phonetic = 0;
    while (part.next()) {
        const QStringView element = part.xml.name();
        if (part.xml.isStartElement()) {
            if (element == u"row") {
                const qint64 r = part.xml.attributes().value(u"r").toLongLong();
                line = r > 0 ? r : line + 1;
                row.clear();
                column = -1;
            } else if (element == u"c") {
                const auto attributes = part.xml.attributes();
                const QStringView ref = attributes.value(u"r");
                column = ref.isEmpty() ? column + 1 : columnIndex(ref);
                if (column < 0 || column >= kMaxColumns) {
                    part.abort(damaged(QStringLiteral("bad cell reference")));
                    break;
                }
                type = attributes.value(u"t").toString();
                style = attributes.value(u"s").toInt();
                value.clear();
                inCell = true;
            } else if (inCell && element == u"v") {
                inValue = type != u"inlineStr";
            } else if (inCell && element == u"is") {
                inInline = true;
            } else if (element == u"rPh") {
                ++phonetic;
            } else if (inInline && element == u"t") {
                inValue = phonetic == 0;
            }
        } else if (part.xml.isCharacters() && inValue) {
            value += part.xml.text();
            if (value.size() > kMaxCellChars)
                part.abort(damaged(QStringLiteral("cell text too long")));
        } else if (part.xml.isEndElement()) {
            if (element == u"v" || element == u"t") {
                inValue = false;
            } else if (element == u"is") {
                inInline = false;
            } else if (element == u"rPh") {
                --phonetic;
            } else if (element == u"c" && inCell) {
                inCell = false;
                if (type == u"s" && !value.isEmpty()) {
                    bool ok = false;
                    const qulonglong index = value.toULongLong(&ok);
                    if (!ok || index >= m_strings.size()) {
                        part.abort(damaged(QStringLiteral("bad shared string index")));
                        break;
                    }
                    value = m_strings[size_t(index)];
                } else if ((type.isEmpty() || type == u"n") && style > 0
                           && size_t(style) < m_styles.size()
                           && m_styles[size_t(style)] != Style::Plain && !value.isEmpty()) {
                    value = dateText(value, m_styles[size_t(style)]);
                }
                if (!value.isEmpty()) {
                    while (row.size() <= column)
                        row.append(QString());
                    row[column] = value;
                }
            } else if (element == u"row" && !row.isEmpty()) {
                if (!handler(row, line))
                    return {};
                row.clear();
            }
        }
    }
    if (part.failed())
        return fail(part.error());
    return {};
}

} // namespace quarry
