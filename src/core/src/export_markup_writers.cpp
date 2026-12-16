#include "export_text.h"
#include "export_writer.h"

#include <quarry/provider_api.h>

#include <QBuffer>
#include <QByteArray>
#include <QDir>
#include <QFileInfo>
#include <QTemporaryFile>

#include <array>
#include <cmath>
#include <cstdint>
#include <memory>
#include <stdexcept>

namespace quarry {

namespace {

using exporttext::CellText;

// Text for XML 1.0 and HTML: markup characters and CR become references; control characters that
// XML forbids become U+FFFD so the file always parses.
void appendEscaped(ByteSink &out, QByteArrayView text)
{
    qsizetype runStart = 0;
    for (qsizetype i = 0; i < text.size(); ++i) {
        const auto c = static_cast<unsigned char>(text[i]);
        QByteArrayView replacement;
        if (c == '&')
            replacement = QByteArrayView("&amp;");
        else if (c == '<')
            replacement = QByteArrayView("&lt;");
        else if (c == '>')
            replacement = QByteArrayView("&gt;");
        else if (c == '"')
            replacement = QByteArrayView("&quot;");
        else if (c == '\r')
            replacement = QByteArrayView("&#13;");
        else if (c < 0x20 && c != '\n' && c != '\t')
            replacement = QByteArrayView("\xEF\xBF\xBD");
        else
            continue;
        out.append(text.sliced(runStart, i - runStart));
        out.append(replacement);
        runStart = i + 1;
    }
    out.append(text.sliced(runStart));
}

// Attribute values additionally keep tab and line feed as references (they would be normalised
// to spaces otherwise).
void appendEscapedAttribute(ByteSink &out, QByteArrayView text)
{
    qsizetype runStart = 0;
    for (qsizetype i = 0; i < text.size(); ++i) {
        const char c = text[i];
        if (c != '\n' && c != '\t')
            continue;
        appendEscaped(out, text.sliced(runStart, i - runStart));
        out.append(c == '\n' ? QByteArrayView("&#10;") : QByteArrayView("&#9;"));
        runStart = i + 1;
    }
    appendEscaped(out, text.sliced(runStart));
}

// <resultset><row><field name="..">text</field>...</row></resultset>. Column names are attributes
// because they are not valid element names in general; NULL is null="true" (empty text is not).
class XmlWriter final : public ExportWriter
{
public:
    void begin(const std::vector<ColumnInfo> &columns, ByteSink &out) override
    {
        m_columns = columns.size();
        out.append(QByteArrayView("<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<resultset>\n"));
        m_names.reserve(columns.size());
        for (const ColumnInfo &column : columns) {
            QBuffer buffer;
            buffer.open(QIODevice::WriteOnly);
            ByteSink sink(buffer);
            sink.append(QByteArrayView("<field name=\""));
            appendEscapedAttribute(sink, column.name.toUtf8());
            sink.append('"');
            sink.flush();
            m_names.push_back(buffer.data());
        }
    }

    void writeBatch(const ResultBatch &batch, ByteSink &out) override
    {
        CellText cells;
        for (qsizetype row = 0; row < batch.rowCount; ++row) {
            out.append(QByteArrayView("<row>"));
            for (size_t c = 0; c < m_columns; ++c) {
                out.append(m_names[c]);
                if (batch.columns[c].typeAt(row) == ValueType::Null) {
                    out.append(QByteArrayView(" null=\"true\"/>"));
                    continue;
                }
                out.append('>');
                appendEscaped(out, cells.text(batch.columns[c], row));
                out.append(QByteArrayView("</field>"));
            }
            out.append(QByteArrayView("</row>\n"));
        }
    }

    void end(ByteSink &out) override { out.append(QByteArrayView("</resultset>\n")); }

private:
    size_t m_columns = 0;
    std::vector<QByteArray> m_names;
};

class HtmlWriter final : public ExportWriter
{
public:
    explicit HtmlWriter(const ExportOptions &options)
        : m_header(options.header)
    { }

    void begin(const std::vector<ColumnInfo> &columns, ByteSink &out) override
    {
        m_columns = columns.size();
        out.append(QByteArrayView("<!DOCTYPE html>\n<html>\n<head>\n<meta charset=\"utf-8\">\n"
                                  "<title>Quarry export</title>\n</head>\n<body>\n<table>\n"));
        if (m_header && !columns.empty()) {
            out.append(QByteArrayView("<thead>\n<tr>"));
            for (const ColumnInfo &column : columns) {
                out.append(QByteArrayView("<th>"));
                appendEscaped(out, column.name.toUtf8());
                out.append(QByteArrayView("</th>"));
            }
            out.append(QByteArrayView("</tr>\n</thead>\n"));
        }
        out.append(QByteArrayView("<tbody>\n"));
    }

    void writeBatch(const ResultBatch &batch, ByteSink &out) override
    {
        CellText cells;
        for (qsizetype row = 0; row < batch.rowCount; ++row) {
            out.append(QByteArrayView("<tr>"));
            for (size_t c = 0; c < m_columns; ++c) {
                if (batch.columns[c].typeAt(row) == ValueType::Null) {
                    out.append(QByteArrayView("<td class=\"null\"></td>"));
                    continue;
                }
                out.append(QByteArrayView("<td>"));
                appendEscaped(out, cells.text(batch.columns[c], row));
                out.append(QByteArrayView("</td>"));
            }
            out.append(QByteArrayView("</tr>\n"));
        }
    }

    void end(ByteSink &out) override
    {
        out.append(QByteArrayView("</tbody>\n</table>\n</body>\n</html>\n"));
    }

private:
    bool m_header;
    size_t m_columns = 0;
};

// ---- XLSX -------------------------------------------------------------------------------------

constexpr qsizetype kMaxXlsxRows = 1048576;
constexpr size_t kMaxXlsxColumns = 16384;
constexpr qsizetype kMaxCellBytes = 32767; // Excel's limit is in characters; bytes >= characters
constexpr int64_t kMaxExactInt = int64_t(1) << 53; // beyond this a double no longer holds it

std::array<uint32_t, 256> makeCrcTable()
{
    std::array<uint32_t, 256> table {};
    for (uint32_t n = 0; n < 256; ++n) {
        uint32_t c = n;
        for (int k = 0; k < 8; ++k)
            c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
        table[n] = c;
    }
    return table;
}

uint32_t crc32Update(uint32_t crc, QByteArrayView data)
{
    static const std::array<uint32_t, 256> table = makeCrcTable();
    crc = ~crc;
    for (const char b : data)
        crc = table[(crc ^ static_cast<unsigned char>(b)) & 0xFF] ^ (crc >> 8);
    return ~crc;
}

void put16(QByteArray &to, uint16_t v)
{
    to.append(char(v & 0xFF));
    to.append(char(v >> 8));
}

void put32(QByteArray &to, uint32_t v)
{
    put16(to, uint16_t(v & 0xFFFF));
    put16(to, uint16_t(v >> 16));
}

struct ZipEntry
{
    QByteArray name;
    uint32_t crc = 0;
    uint32_t size = 0;
    uint32_t offset = 0;
};

// Local file header of a stored entry with known size and CRC.
QByteArray localHeader(const ZipEntry &entry)
{
    QByteArray h;
    put32(h, 0x04034b50);
    put16(h, 20); // version needed
    put16(h, 0); // flags
    put16(h, 0); // method: stored
    put16(h, 0); // time
    put16(h, 0x0021); // date: 1980-01-01, fixed so equal input gives equal files
    put32(h, entry.crc);
    put32(h, entry.size);
    put32(h, entry.size);
    put16(h, uint16_t(entry.name.size()));
    put16(h, 0);
    h.append(entry.name);
    return h;
}

QByteArray centralHeader(const ZipEntry &entry)
{
    QByteArray h;
    put32(h, 0x02014b50);
    put16(h, 20); // version made by
    put16(h, 20); // version needed
    put16(h, 0);
    put16(h, 0);
    put16(h, 0);
    put16(h, 0x0021);
    put32(h, entry.crc);
    put32(h, entry.size);
    put32(h, entry.size);
    put16(h, uint16_t(entry.name.size()));
    put16(h, 0); // extra
    put16(h, 0); // comment
    put16(h, 0); // disk
    put16(h, 0); // internal attributes
    put32(h, 0); // external attributes
    put32(h, entry.offset);
    h.append(entry.name);
    return h;
}

QByteArray columnLetters(size_t index)
{
    QByteArray letters;
    for (size_t n = index + 1; n > 0; n = (n - 1) / 26)
        letters.prepend(char('A' + (n - 1) % 26));
    return letters;
}

// One worksheet with inline strings (no shared-strings table, so rows stream). The sheet XML goes
// to a temporary file while rows arrive; at the end the package is written as a ZIP of stored
// entries, because a stored entry needs its size and CRC before its data and those are only known
// then. Memory use does not depend on the row count.
// shortcut: entries are stored, not deflated (files are ~5-10x larger than Excel's own), when size
// matters add raw deflate with data descriptors.
class XlsxWriter final : public ExportWriter
{
public:
    explicit XlsxWriter(const ExportOptions &options)
        : m_header(options.header)
        , m_tempTemplate(options.filePath.isEmpty()
                             ? QString()
                             : QFileInfo(options.filePath)
                                   .absoluteDir()
                                   .filePath(QStringLiteral(".quarry-xlsx-XXXXXX")))
    { }

    void begin(const std::vector<ColumnInfo> &columns, ByteSink &) override
    {
        if (columns.size() > kMaxXlsxColumns)
            throw std::runtime_error("an XLSX sheet holds at most 16384 columns");
        // Next to the destination, not in the system temp folder (often RAM-backed).
        m_tmp = m_tempTemplate.isEmpty() ? std::make_unique<QTemporaryFile>()
                                         : std::make_unique<QTemporaryFile>(m_tempTemplate);
        if (!m_tmp->open())
            throw std::runtime_error("cannot create a temporary file for the XLSX sheet");
        m_sheet = std::make_unique<ByteSink>(*m_tmp);
        m_sheet->append(QByteArrayView(
            "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n"
            "<worksheet xmlns=\"http://schemas.openxmlformats.org/spreadsheetml/2006/main\">"
            "<sheetData>"));
        m_letters.reserve(columns.size());
        for (size_t c = 0; c < columns.size(); ++c)
            m_letters.push_back(columnLetters(c));
        if (m_header && !columns.empty()) {
            beginRow();
            for (size_t c = 0; c < columns.size(); ++c)
                appendString(c, columns[c].name.toUtf8());
            m_sheet->append(QByteArrayView("</row>"));
        }
    }

    void writeBatch(const ResultBatch &batch, ByteSink &) override
    {
        CellText cells;
        char number[exporttext::kNumberBufferSize];
        for (qsizetype row = 0; row < batch.rowCount; ++row) {
            beginRow();
            for (size_t c = 0; c < m_letters.size(); ++c) {
                const ColumnBuffer &column = batch.columns[c];
                switch (column.typeAt(row)) {
                case ValueType::Null:
                    break; // an absent cell is an empty cell
                case ValueType::Bool:
                    beginCell(c, " t=\"b\"");
                    m_sheet->append(column.int64At(row) != 0 ? QByteArrayView("<v>1</v></c>")
                                                             : QByteArrayView("<v>0</v></c>"));
                    break;
                case ValueType::Int64: {
                    const int64_t v = column.int64At(row);
                    if (v > kMaxExactInt || v < -kMaxExactInt) {
                        appendString(c, exporttext::formatInt64(number, v));
                    } else {
                        appendNumber(c, exporttext::formatInt64(number, v));
                    }
                    break;
                }
                case ValueType::Double: {
                    const double v = column.doubleAt(row);
                    if (std::isfinite(v))
                        appendNumber(c, exporttext::formatDouble(number, v));
                    else
                        appendString(c, cells.text(column, row));
                    break;
                }
                case ValueType::Decimal: {
                    const QByteArrayView text = column.bytesAt(row);
                    // 15 digits is what a spreadsheet number keeps; longer decimals stay text.
                    if (text.size() <= 15 && exporttext::isJsonNumber(text))
                        appendNumber(c, text);
                    else
                        appendString(c, text);
                    break;
                }
                default:
                    appendString(c, cells.text(column, row));
                }
            }
            m_sheet->append(QByteArrayView("</row>"));
        }
    }

    void end(ByteSink &out) override
    {
        if (!m_sheet)
            return;
        m_sheet->append(QByteArrayView("</sheetData></worksheet>\n"));
        if (!m_sheet->flush() || m_sheet->failed())
            throw std::runtime_error("cannot write the temporary XLSX sheet");
        const qint64 sheetSize = m_tmp->size();
        // The margin covers the fixed parts and headers (a few KiB): every offset must fit 32 bits
        // because the ZIP has no ZIP64 records.
        if (sheetSize >= qint64(0xFFFFFFFF) - qint64(1024) * 1024)
            throw std::runtime_error("the XLSX sheet is larger than 4 GiB");

        // Pass 1: CRC of the sheet.
        uint32_t crc = 0;
        if (!m_tmp->seek(0))
            throw std::runtime_error("cannot read back the temporary XLSX sheet");
        QByteArray chunk;
        for (;;) {
            chunk = m_tmp->read(qint64(64) * 1024);
            if (chunk.isEmpty())
                break;
            crc = crc32Update(crc, chunk);
        }
        if (m_tmp->pos() != sheetSize)
            throw std::runtime_error("cannot read back the temporary XLSX sheet");

        struct Part
        {
            QByteArray name;
            QByteArray data; // empty for the sheet, which comes from the temporary file
        };
        const std::array<Part, 5> parts { {
            { "[Content_Types].xml",
              "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n"
              "<Types xmlns=\"http://schemas.openxmlformats.org/package/2006/content-types\">"
              "<Default Extension=\"rels\" "
              "ContentType=\"application/vnd.openxmlformats-package.relationships+xml\"/>"
              "<Default Extension=\"xml\" ContentType=\"application/xml\"/>"
              "<Override PartName=\"/xl/workbook.xml\" "
              "ContentType=\"application/vnd.openxmlformats-officedocument.spreadsheetml.sheet."
              "main+xml\"/>"
              "<Override PartName=\"/xl/worksheets/sheet1.xml\" "
              "ContentType=\"application/vnd.openxmlformats-officedocument.spreadsheetml."
              "worksheet+xml\"/></Types>" },
            { "_rels/.rels",
              "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n"
              "<Relationships "
              "xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">"
              "<Relationship Id=\"rId1\" "
              "Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/"
              "officeDocument\" Target=\"xl/workbook.xml\"/></Relationships>" },
            { "xl/workbook.xml",
              "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n"
              "<workbook xmlns=\"http://schemas.openxmlformats.org/spreadsheetml/2006/main\" "
              "xmlns:r=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships\">"
              "<sheets><sheet name=\"Sheet1\" sheetId=\"1\" r:id=\"rId1\"/></sheets></workbook>" },
            { "xl/_rels/workbook.xml.rels",
              "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n"
              "<Relationships "
              "xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">"
              "<Relationship Id=\"rId1\" "
              "Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/"
              "worksheet\" Target=\"worksheets/sheet1.xml\"/></Relationships>" },
            { "xl/worksheets/sheet1.xml", {} },
        } };

        std::vector<ZipEntry> entries;
        for (const Part &part : parts) {
            ZipEntry entry;
            entry.name = part.name;
            entry.offset = uint32_t(out.bytes());
            if (part.data.isEmpty()) {
                entry.crc = crc;
                entry.size = uint32_t(sheetSize);
                out.append(localHeader(entry));
                if (!m_tmp->seek(0))
                    throw std::runtime_error("cannot read back the temporary XLSX sheet");
                qint64 copied = 0;
                for (;;) {
                    chunk = m_tmp->read(qint64(64) * 1024);
                    if (chunk.isEmpty())
                        break;
                    copied += chunk.size();
                    out.append(chunk);
                }
                if (copied != sheetSize)
                    throw std::runtime_error("cannot read back the temporary XLSX sheet");
            } else {
                entry.crc = crc32Update(0, part.data);
                entry.size = uint32_t(part.data.size());
                out.append(localHeader(entry));
                out.append(part.data);
            }
            entries.push_back(entry);
        }
        const auto directoryStart = uint32_t(out.bytes());
        for (const ZipEntry &entry : entries)
            out.append(centralHeader(entry));
        const auto directorySize = uint32_t(out.bytes()) - directoryStart;
        QByteArray tail;
        put32(tail, 0x06054b50);
        put16(tail, 0);
        put16(tail, 0);
        put16(tail, uint16_t(entries.size()));
        put16(tail, uint16_t(entries.size()));
        put32(tail, directorySize);
        put32(tail, directoryStart);
        put16(tail, 0);
        out.append(tail);
        m_sheet.reset(); // the temporary file is not needed any more
        m_tmp.reset();
    }

private:
    void beginRow()
    {
        if (++m_row > kMaxXlsxRows)
            throw std::runtime_error("an XLSX sheet holds at most 1048576 rows");
        if (m_sheet->failed())
            throw std::runtime_error("cannot write the temporary XLSX sheet");
        m_sheet->append(QByteArrayView("<row r=\""));
        m_sheet->append(QByteArray::number(m_row));
        m_sheet->append(QByteArrayView("\">"));
    }

    void beginCell(size_t column, QByteArrayView attributes)
    {
        m_sheet->append(QByteArrayView("<c r=\""));
        m_sheet->append(m_letters[column]);
        m_sheet->append(QByteArray::number(m_row));
        m_sheet->append('"');
        m_sheet->append(attributes);
        m_sheet->append('>');
    }

    void appendNumber(size_t column, QByteArrayView text)
    {
        beginCell(column, {});
        m_sheet->append(QByteArrayView("<v>"));
        m_sheet->append(text);
        m_sheet->append(QByteArrayView("</v></c>"));
    }

    void appendString(size_t column, QByteArrayView text)
    {
        if (text.size() > kMaxCellBytes) {
            qsizetype cut = kMaxCellBytes;
            while (cut > 0 && (static_cast<unsigned char>(text[cut]) & 0xC0) == 0x80)
                --cut; // do not split a UTF-8 sequence
            text = text.first(cut);
        }
        beginCell(column, " t=\"inlineStr\"");
        m_sheet->append(QByteArrayView("<is><t xml:space=\"preserve\">"));
        appendEscaped(*m_sheet, text);
        m_sheet->append(QByteArrayView("</t></is></c>"));
    }

    bool m_header;
    QString m_tempTemplate;
    qsizetype m_row = 0;
    std::vector<QByteArray> m_letters;
    std::unique_ptr<QTemporaryFile> m_tmp;
    std::unique_ptr<ByteSink> m_sheet;
};

} // namespace

std::unique_ptr<ExportWriter> makeXmlExportWriter()
{
    return std::make_unique<XmlWriter>();
}

std::unique_ptr<ExportWriter> makeHtmlExportWriter(const ExportOptions &options)
{
    return std::make_unique<HtmlWriter>(options);
}

std::unique_ptr<ExportWriter> makeXlsxExportWriter(const ExportOptions &options)
{
    return std::make_unique<XlsxWriter>(options);
}

} // namespace quarry
