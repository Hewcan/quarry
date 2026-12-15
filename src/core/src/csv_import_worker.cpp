#include "csv_import_worker.h"

#include <QCoreApplication>

namespace quarry {

namespace {

Error makeError(ErrorKind kind, const QString &message, const QString &detail = {})
{
    return Error { kind, message, detail, {}, {} };
}

// The text forms the H5 exporter writes, plus the usual spellings of a boolean.
std::optional<bool> parseBool(const QString &text)
{
    const QString t = text.trimmed().toLower();
    if (t == u"true" || t == u"t" || t == u"1" || t == u"yes" || t == u"y")
        return true;
    if (t == u"false" || t == u"f" || t == u"0" || t == u"no" || t == u"n")
        return false;
    return std::nullopt;
}

} // namespace

CsvImportWorker::CsvImportWorker(CsvImportOptions options)
    : m_options(std::move(options))
{ }

CsvImportWorker::~CsvImportWorker() = default;

void CsvImportWorker::open()
{
    m_file.setFileName(m_options.filePath);
    if (!m_file.open(QIODevice::ReadOnly)) {
        m_failed = true;
        emit failed(makeError(m_file.error() == QFileDevice::PermissionsError
                                  ? ErrorKind::Permission
                                  : ErrorKind::NotFound,
                              tr("The file cannot be opened."), m_file.errorString()));
        return;
    }
    m_reader = std::make_unique<CsvReader>(m_file, m_options.format);
    if (m_options.format.header) {
        QStringList header;
        const Result<bool> r = m_reader->readRecord(header);
        if (!r) {
            m_failed = true;
            emit failed(r.error());
            return;
        }
        m_fieldCount = header.size();
    }
    emit opened();
}

qsizetype CsvImportWorker::maxMappedSource() const
{
    int top = -1;
    for (const CsvColumnMapping &m : m_options.mapping)
        top = qMax(top, m.source);
    return top;
}

void CsvImportWorker::close()
{
    m_reader.reset();
    m_file.close();
}

std::optional<Error> CsvImportWorker::convertRow(const QStringList &fields, QVariantList &out) const
{
    for (const CsvColumnMapping &m : m_options.mapping) {
        if (m.source < 0)
            continue;
        if (m.source >= fields.size())
            return makeError(ErrorKind::Syntax,
                             tr("The row has fewer fields than the mapping needs."));
        const QString &text = fields.at(m.source);
        if (text.isEmpty() && (m_options.emptyAsNull || m.type != ValueType::Text)) {
            out.append(QVariant());
            continue;
        }
        switch (m.type) {
        case ValueType::Bool: {
            const std::optional<bool> b = parseBool(text);
            if (!b)
                return makeError(ErrorKind::Syntax,
                                 tr("\"%1\" is not a boolean (column %2).").arg(text, m.target));
            out.append(*b);
            break;
        }
        case ValueType::Int64: {
            bool ok = false;
            const qlonglong v = text.trimmed().toLongLong(&ok);
            if (!ok)
                return makeError(ErrorKind::Syntax,
                                 tr("\"%1\" is not an integer (column %2).").arg(text, m.target));
            out.append(v);
            break;
        }
        case ValueType::Double: {
            bool ok = false;
            const double v = text.trimmed().toDouble(&ok);
            if (!ok)
                return makeError(ErrorKind::Syntax,
                                 tr("\"%1\" is not a number (column %2).").arg(text, m.target));
            out.append(v);
            break;
        }
        case ValueType::Bytes: {
            const auto decoded = QByteArray::fromBase64Encoding(
                text.toUtf8(),
                QByteArray::Base64Encoding | QByteArray::AbortOnBase64DecodingErrors);
            if (!decoded)
                return makeError(ErrorKind::Syntax,
                                 tr("The value is not valid base64 (column %1).").arg(m.target));
            out.append(*decoded);
            break;
        }
        default:
            out.append(text);
            break;
        }
    }
    return std::nullopt;
}

void CsvImportWorker::readBatch(int rows)
{
    if (m_failed || !m_reader)
        return;
    QVariantList parameters;
    std::vector<CsvRowError> errors;
    qint64 good = 0;
    qint64 skipped = 0;
    bool atEnd = false;
    QStringList fields;

    while (good < rows) {
        const Result<bool> r = m_reader->readRecord(fields);
        if (!r) {
            m_failed = true;
            emit failed(r.error());
            return;
        }
        if (!r.value()) {
            atEnd = true;
            break;
        }
        std::optional<Error> problem;
        QVariantList row;
        // No header: the first row that reaches every mapped field sets the width, so a
        // truncated first row is skipped instead of making every later row look wrong.
        if (m_fieldCount < 0 && fields.size() > maxMappedSource())
            m_fieldCount = fields.size();
        if (m_fieldCount < 0)
            problem = makeError(ErrorKind::Syntax,
                                tr("The row has fewer fields than the mapping needs."));
        else if (fields.size() != m_fieldCount)
            problem = makeError(
                ErrorKind::Syntax,
                tr("The row has %1 fields, expected %2.").arg(fields.size()).arg(m_fieldCount));
        else
            problem = convertRow(fields, row);
        if (!problem) {
            parameters += row;
            ++good;
            continue;
        }
        ++skipped;
        ++m_skippedTotal;
        if (m_reportedErrors < kMaxReportedErrors) {
            ++m_reportedErrors;
            errors.push_back(CsvRowError { m_reader->recordLine(), problem->message });
        }
        if (m_skippedTotal > m_options.maxErrors) {
            m_failed = true;
            emit failed(makeError(ErrorKind::Syntax,
                                  tr("The import stopped at line %1: %2")
                                      .arg(m_reader->recordLine())
                                      .arg(problem->message),
                                  tr("%1 rows did not fit; the limit is %2.")
                                      .arg(m_skippedTotal)
                                      .arg(m_options.maxErrors)));
            return;
        }
    }
    emit batch(good, skipped, std::move(parameters), atEnd, std::move(errors));
}

} // namespace quarry
