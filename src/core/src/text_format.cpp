#include <quarry/provider_api.h>
#include <quarry/text_format.h>

#include <QRegularExpression>
#include <QSet>

#include <algorithm>

namespace quarry {
namespace {

using Cell = std::optional<QString>;
using Kind = TextTable::Kind;

QString oneLine(QString text)
{
    for (QChar &ch : text)
        if (ch == u'\t' || ch == u'\n' || ch == u'\r')
            ch = u' ';
    return text;
}

bool isNumber(const QString &text)
{
    // The JSON grammar: what both JSON and SQL take without quotes.
    static const QRegularExpression number(QRegularExpression::anchoredPattern(
        QStringLiteral(R"(-?(?:0|[1-9]\d*)(?:\.\d+)?(?:[eE][+-]?\d+)?)")));
    return number.match(text).hasMatch();
}

QString csvField(const Cell &cell)
{
    if (!cell)
        return {};
    static const QRegularExpression special(QStringLiteral(R"([",\r\n])"));
    if (!cell->isEmpty() && !cell->contains(special))
        return *cell;
    return u'"' + QString(*cell).replace(u'"', QStringLiteral("\"\"")) + u'"';
}

QString jsonString(const QString &text)
{
    QString out(u'"');
    for (const QChar ch : text) {
        if (ch == u'"' || ch == u'\\')
            out += u'\\';
        if (ch == u'\n')
            out += QStringLiteral("\\n");
        else if (ch == u'\r')
            out += QStringLiteral("\\r");
        else if (ch == u'\t')
            out += QStringLiteral("\\t");
        else if (ch.unicode() < 0x20)
            out += QStringLiteral("\\u%1").arg(static_cast<uint>(ch.unicode()), 4, 16, QChar(u'0'));
        else
            out += ch;
    }
    return out + u'"';
}

QString jsonValue(const Cell &cell, Kind kind)
{
    if (!cell)
        return QStringLiteral("null");
    if (kind == Kind::Number && isNumber(*cell))
        return *cell;
    if (kind == Kind::Boolean && (*cell == u"true" || *cell == u"false"))
        return *cell;
    // A JSON column already holds JSON text.
    if (kind == Kind::Json && !cell->isEmpty())
        return *cell;
    return jsonString(*cell);
}

QString sqlValue(const Cell &cell, Kind kind, const ISqlDialect *dialect)
{
    if (!cell)
        return QStringLiteral("NULL");
    if (kind == Kind::Number && isNumber(*cell))
        return *cell;
    if (kind == Kind::Boolean && (*cell == u"true" || *cell == u"false"))
        return cell->toUpper();
    if (kind == Kind::Binary && cell->startsWith(u"0x"))
        return QStringLiteral("X'%1'").arg(cell->mid(2));
    if (dialect != nullptr)
        return dialect->quoteLiteral(*cell);
    return u'\'' + QString(*cell).replace(u'\'', QStringLiteral("''")) + u'\'';
}

QString quoted(const QString &name, const ISqlDialect *dialect)
{
    if (dialect != nullptr)
        return dialect->quoteIdentifier(name);
    return u'"' + QString(name).replace(u'"', QStringLiteral("\"\"")) + u'"';
}

QStringList separated(const TextTable &data, bool header, QChar delimiter, bool csv)
{
    QStringList lines;
    const auto line = [&](const std::vector<Cell> &cells) {
        QStringList fields;
        for (const Cell &cell : cells)
            fields << (csv ? csvField(cell) : oneLine(cell.value_or(QString())));
        lines << fields.join(delimiter);
    };
    if (header)
        line({ data.columns.cbegin(), data.columns.cend() });
    for (const auto &row : data.rows)
        line(row);
    return lines;
}

QStringList markdown(const TextTable &data)
{
    const auto escape = [](QString text) {
        text.replace(u'|', QStringLiteral("\\|"));
        text.replace(QStringLiteral("\r\n"), QStringLiteral("<br>"));
        text.replace(u'\n', QStringLiteral("<br>"));
        return oneLine(text);
    };
    const auto line = [](const QStringList &fields) {
        return QStringLiteral("| %1 |").arg(fields.join(QStringLiteral(" | ")));
    };
    QStringList fields;
    for (const QString &name : data.columns)
        fields << escape(name);
    QStringList lines { line(fields) };
    fields.fill(QStringLiteral("---"));
    lines << line(fields);
    for (const auto &row : data.rows) {
        fields.clear();
        for (const Cell &cell : row)
            fields << escape(cell.value_or(QString()));
        lines << line(fields);
    }
    return lines;
}

QStringList json(const TextTable &data)
{
    // Two columns with one name (a join) would make one key swallow the other.
    QStringList keys;
    QSet<QString> used;
    for (const QString &name : data.columns) {
        QString key = name;
        for (int n = 2; used.contains(key); ++n)
            key = QStringLiteral("%1_%2").arg(name).arg(n);
        used.insert(key);
        keys << jsonString(key);
    }
    QStringList lines { QStringLiteral("[") };
    for (size_t r = 0; r < data.rows.size(); ++r) {
        QStringList fields;
        for (size_t c = 0; c < data.rows[r].size(); ++c)
            fields << keys[static_cast<qsizetype>(c)] + QStringLiteral(": ")
                    + jsonValue(data.rows[r][c], data.kinds[c]);
        lines << QStringLiteral("  {%1}%2")
                     .arg(fields.join(QStringLiteral(", ")),
                          r + 1 < data.rows.size() ? QStringLiteral(",") : QString());
    }
    lines << QStringLiteral("]");
    return lines;
}

QStringList plain(const TextTable &data)
{
    const qsizetype count = data.columns.size();
    std::vector<qsizetype> widths;
    for (const QString &name : data.columns)
        widths.push_back(oneLine(name).size());
    for (const auto &row : data.rows)
        for (size_t c = 0; c < row.size(); ++c)
            widths[c] = std::max(widths[c], row[c].value_or(QString()).size());

    const auto line = [&](const QStringList &fields, bool alignNumbers) {
        QString out;
        for (qsizetype c = 0; c < count; ++c) {
            const auto i = static_cast<size_t>(c);
            const bool right = alignNumbers && data.kinds[i] == Kind::Number;
            const QString field
                = right ? fields[c].rightJustified(widths[i]) : fields[c].leftJustified(widths[i]);
            out += (c > 0 ? QStringLiteral("  ") : QString()) + field;
        }
        while (out.endsWith(u' '))
            out.chop(1);
        return out;
    };
    QStringList fields;
    for (const QString &name : data.columns)
        fields << oneLine(name);
    QStringList lines { line(fields, false) };
    fields.clear();
    for (const qsizetype width : widths)
        fields << QString(width, u'-');
    lines << line(fields, false);
    for (const auto &row : data.rows) {
        fields.clear();
        for (const Cell &cell : row)
            fields << oneLine(cell.value_or(QString()));
        lines << line(fields, true);
    }
    return lines;
}

QStringList inserts(const TextTable &data, const ISqlDialect *dialect, const QString &table)
{
    QStringList columns;
    for (const QString &name : data.columns)
        columns << quoted(name, dialect);
    const QString head = QStringLiteral("INSERT INTO %1 (%2) VALUES (")
                             .arg(table, columns.join(QStringLiteral(", ")));
    QStringList lines;
    for (const auto &row : data.rows) {
        QStringList values;
        for (size_t c = 0; c < row.size(); ++c)
            values << sqlValue(row[c], data.kinds[c], dialect);
        lines << head + values.join(QStringLiteral(", ")) + QStringLiteral(");");
    }
    return lines;
}

} // namespace

QString formatText(TextFormat format, const TextTable &data, bool header,
                   const ISqlDialect *dialect, const QString &table)
{
    if (data.columns.isEmpty())
        return {};
    switch (format) {
    case TextFormat::Csv:
        return separated(data, header, u',', true).join(u'\n');
    case TextFormat::Tsv:
        return separated(data, header, u'\t', false).join(u'\n');
    case TextFormat::Markdown:
        return markdown(data).join(u'\n');
    case TextFormat::Json:
        return json(data).join(u'\n');
    case TextFormat::PlainText:
        return plain(data).join(u'\n');
    case TextFormat::SqlInsert:
        return inserts(data, dialect, table).join(u'\n');
    case TextFormat::SqlInList: {
        QStringList values;
        for (const auto &row : data.rows)
            if (row.front())
                values << sqlValue(row.front(), data.kinds.front(), dialect);
        return values.isEmpty() ? QString() : u'(' + values.join(QStringLiteral(", ")) + u')';
    }
    }
    return {};
}

} // namespace quarry
