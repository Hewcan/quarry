#include <quarry/csv_reader.h>

#include <QCoreApplication>
#include <QIODevice>

namespace quarry {

namespace {

constexpr qint64 kChunkBytes = qint64(64) * 1024;

Error syntaxError(const QString &message)
{
    return Error { ErrorKind::Syntax, message, {}, {}, {} };
}

} // namespace

CsvReader::CsvReader(QIODevice &device, CsvFormat format)
    : m_device(device)
    , m_format(format)
{ }

CsvReader::~CsvReader() = default;

bool CsvReader::fill(Error &error)
{
    // Drop what was consumed so the buffer never grows with the file.
    if (m_pos > 0) {
        m_text.remove(0, m_pos);
        m_pos = 0;
    }
    if (m_failed) {
        error = m_error;
        return false;
    }
    const auto fail = [&] {
        error = syntaxError(QCoreApplication::translate(
            "quarry::CsvReader", "The file is not valid in the selected encoding."));
        // Sticky: nothing decoded after a bad chunk may be read as data.
        m_failed = true;
        m_error = error;
        m_text.clear();
        m_pos = 0;
        return false;
    };
    while (!m_eof && m_text.isEmpty()) {
        QByteArray bytes = m_device.read(kChunkBytes);
        if (bytes.isEmpty()) {
            m_eof = true;
            // A sequence cut off by the end of the file stays inside the decoder unnoticed.
            if (truncatedAtEnd())
                return fail();
            break;
        }
        m_tail = (m_tail + bytes).right(4);
        m_oddBytes = (m_oddBytes + bytes.size()) % 2 != 0;
        if (!m_started) {
            m_started = true;
            QStringConverter::Encoding enc = QStringConverter::Utf8;
            qsizetype skip = 0;
            const bool bomLe = bytes.startsWith("\xff\xfe");
            const bool bomBe = bytes.startsWith("\xfe\xff");
            if (m_format.encoding == CsvEncoding::Latin1) {
                enc = QStringConverter::Latin1;
            } else if (m_format.encoding == CsvEncoding::Utf16
                       || (m_format.encoding == CsvEncoding::Auto && (bomLe || bomBe))) {
                enc = bomBe ? QStringConverter::Utf16BE : QStringConverter::Utf16LE;
                if (bomLe || bomBe)
                    skip = 2;
            } else if (bytes.startsWith("\xef\xbb\xbf")) {
                skip = 3;
            }
            m_utf16 = enc == QStringConverter::Utf16LE || enc == QStringConverter::Utf16BE;
            m_latin1 = enc == QStringConverter::Latin1;
            m_decoder = std::make_unique<QStringDecoder>(enc);
            bytes.remove(0, skip);
        }
        m_text = m_decoder->decode(bytes);
        if (m_decoder->hasError())
            return fail();
    }
    return !m_text.isEmpty();
}

bool CsvReader::truncatedAtEnd() const
{
    if (!m_started)
        return false;
    if (m_utf16)
        return m_oddBytes;
    if (m_latin1)
        return false;
    // UTF-8: a lead byte near the end whose sequence needs more bytes than the file has left.
    for (int back = 1; back <= qMin<qsizetype>(3, m_tail.size()); ++back) {
        const auto b = static_cast<uchar>(m_tail.at(m_tail.size() - back));
        if ((b & 0xC0) == 0x80)
            continue; // continuation byte, keep looking for its lead
        const int need = b >= 0xF0 ? 4 : b >= 0xE0 ? 3 : b >= 0xC0 ? 2 : 1;
        return need > back;
    }
    return false;
}

int CsvReader::peek(Error &error)
{
    if (m_pos >= m_text.size() && !fill(error))
        return -1;
    return m_text.at(m_pos).unicode();
}

int CsvReader::take(Error &error)
{
    const int ch = peek(error);
    if (ch >= 0)
        ++m_pos;
    return ch;
}

Result<bool> CsvReader::readRecord(QStringList &fields)
{
    fields.clear();
    Error error;
    QString field;
    bool inQuotes = false;
    bool fieldQuoted = false;
    bool any = false;
    const int delimiter = m_format.delimiter.unicode();
    const int quote = m_format.quote.unicode();

    for (;;) {
        const int ch = take(error);
        if (ch < 0) {
            if (!error.message.isEmpty())
                return Unexpected { error };
            if (inQuotes)
                return Unexpected { syntaxError(
                    QCoreApplication::translate("quarry::CsvReader",
                                                "A quoted value is not closed (line %1).")
                        .arg(m_recordLine)) };
            if (!any)
                return false;
            fields.append(field);
            return true;
        }
        if (!any) {
            // Blank lines before a record are skipped.
            if (ch == '\n') {
                ++m_line;
                continue;
            }
            if (ch == '\r') {
                if (peek(error) == '\n')
                    ++m_pos;
                ++m_line;
                continue;
            }
            any = true;
            m_recordLine = m_line;
        }
        if (inQuotes) {
            if (ch == quote) {
                if (peek(error) == quote) {
                    ++m_pos;
                    field.append(QChar(quote));
                } else {
                    inQuotes = false;
                }
            } else {
                if (ch == '\n')
                    ++m_line;
                field.append(QChar(ch));
            }
            continue;
        }
        if (ch == quote && field.isEmpty() && !fieldQuoted) {
            inQuotes = true;
            fieldQuoted = true;
        } else if (ch == delimiter) {
            fields.append(field);
            field.clear();
            fieldQuoted = false;
        } else if (ch == '\n' || ch == '\r') {
            if (ch == '\r' && peek(error) == '\n')
                ++m_pos;
            ++m_line;
            fields.append(field);
            return true;
        } else {
            field.append(QChar(ch));
        }
    }
}

} // namespace quarry
