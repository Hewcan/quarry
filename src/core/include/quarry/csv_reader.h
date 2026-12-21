#pragma once

#include <quarry/result.h>

#include <QChar>
#include <QString>
#include <QStringConverter>
#include <QStringList>

#include <cstdint>
#include <memory>

class QIODevice;

namespace quarry {

enum class CsvEncoding : uint8_t { Auto, Utf8, Utf16, Latin1 };

// How a delimited text file is split into fields. Quotes follow RFC 4180 (a doubled quote inside a
// quoted field is a literal quote; quoted fields may contain delimiters and line breaks).
struct CsvFormat
{
    QChar delimiter = QLatin1Char(',');
    QChar quote = QLatin1Char('"');
    bool header = true; // the first record holds column names
    // Auto: a byte order mark picks UTF-8/UTF-16, otherwise UTF-8.
    CsvEncoding encoding = CsvEncoding::Auto;
};

// Incremental record reader: memory use is one chunk plus one record, whatever the file size.
// Blank lines are skipped. CR, LF and CRLF end a record. Not thread-safe.
class CsvReader
{
public:
    // `device` must be open for reading and outlive the reader.
    CsvReader(QIODevice &device, CsvFormat format);
    ~CsvReader();
    CsvReader(const CsvReader &) = delete;
    CsvReader &operator=(const CsvReader &) = delete;

    // true: `fields` holds the next record. false: end of file. Errors: text that is not valid in
    // the encoding or a quote that is never closed.
    Result<bool> readRecord(QStringList &fields);
    // 1-based line where the last record read starts (for messages).
    qint64 recordLine() const { return m_recordLine; }

private:
    bool fill(Error &error); // false at end of input or on error (error.message set)
    bool truncatedAtEnd() const;
    int peek(Error &error);
    int take(Error &error);

    QIODevice &m_device;
    CsvFormat m_format;
    QString m_text;
    qsizetype m_pos = 0;
    std::unique_ptr<QStringDecoder> m_decoder;
    bool m_started = false;
    bool m_eof = false;
    bool m_failed = false; // sticky: a bad chunk poisons every later read
    Error m_error;
    QByteArray m_tail; // last bytes read, to spot a sequence cut off at the end
    bool m_oddBytes = false;
    bool m_utf16 = false;
    bool m_latin1 = false;
    qint64 m_line = 1;
    qint64 m_recordLine = 1;
};

} // namespace quarry
