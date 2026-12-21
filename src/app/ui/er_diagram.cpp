#include "er_diagram.h"

#include <QCoreApplication>
#include <QVariantMap>

#include <algorithm>
#include <cmath>
#include <functional>

namespace quarry::ui {

namespace {

QString tr(const char *text, const char *disambiguation = nullptr, int n = -1)
{
    return QCoreApplication::translate("quarry::ui::ErDiagram", text, disambiguation, n);
}

QString escapeXml(const QString &s)
{
    QString out;
    out.reserve(s.size());
    for (const QChar c : s) {
        if (c == QLatin1Char('&'))
            out += QStringLiteral("&amp;");
        else if (c == QLatin1Char('<'))
            out += QStringLiteral("&lt;");
        else if (c == QLatin1Char('>'))
            out += QStringLiteral("&gt;");
        else if (c == QLatin1Char('"'))
            out += QStringLiteral("&quot;");
        else
            out += c;
    }
    return out;
}

int shownRows(const ErTable &t)
{
    return std::min<int>(static_cast<int>(t.columns.size()), ErDiagram::kMaxRows);
}

} // namespace

int ErDiagram::indexOf(const QString &table) const
{
    for (int i = 0; i < m_tables.size(); ++i)
        if (m_tables[i].name == table)
            return i;
    return -1;
}

double ErDiagram::boxHeight(const ErTable &table)
{
    const int more = table.columns.size() > kMaxRows ? 1 : 0;
    return kHeaderHeight + (shownRows(table) + more) * kRowHeight + 6;
}

ErDiagram ErDiagram::build(QList<ErTable> tables, QList<ErRelation> relations)
{
    ErDiagram d;
    d.m_tables = std::move(tables);
    d.m_relations = std::move(relations);
    const int n = static_cast<int>(d.m_tables.size());

    QList<QList<int>> in(n); // tables that point to each table
    struct Pair
    {
        int from;
        int to;
    };
    QList<Pair> pairs;
    for (const ErRelation &r : std::as_const(d.m_relations)) {
        const int a = d.indexOf(r.fromTable);
        const int b = d.indexOf(r.toTable);
        if (a < 0 || b < 0)
            continue;
        pairs.append({ a, b });
        if (a != b)
            in[b].append(a);
    }

    // Layer = longest chain of tables pointing at it; a DFS that skips the edge closing a cycle
    // keeps it finite. Referenced tables end up to the right of the ones that reference them.
    // shortcut: recursion depth is the chain of references (tens, not thousands).
    QList<int> layer(n, 0);
    QList<int> state(n, 0); // 0 new, 1 open, 2 done
    std::function<int(int)> depth = [&](int t) -> int {
        if (state[t] == 2)
            return layer[t];
        state[t] = 1;
        int best = 0;
        for (const int p : std::as_const(in[t]))
            if (state[p] != 1)
                best = std::max(best, depth(p) + 1);
        state[t] = 2;
        layer[t] = best;
        return best;
    };
    for (int t = 0; t < n; ++t)
        depth(t);

    int layers = 0;
    for (const int l : std::as_const(layer))
        layers = std::max(layers, l + 1);
    QList<QList<int>> columns(layers);
    for (int t = 0; t < n; ++t)
        columns[layer[t]].append(t);

    // One barycenter sweep left to right: a table goes near the tables that point at it. The first
    // layer keeps the given order (alphabetical, from the tree).
    QList<double> order(n, 0);
    for (int l = 0; l < layers; ++l) {
        if (l > 0) {
            for (const int t : std::as_const(columns[l])) {
                double sum = 0;
                int count = 0;
                for (const int p : std::as_const(in[t]))
                    if (layer[p] < l) {
                        sum += order[p];
                        ++count;
                    }
                order[t] = count > 0 ? sum / count : 1e9;
            }
            std::stable_sort(columns[l].begin(), columns[l].end(),
                             [&](int a, int b) { return order[a] < order[b]; });
        }
        for (int i = 0; i < columns[l].size(); ++i)
            order[columns[l][i]] = i;
    }

    // A tall layer (a schema without foreign keys, 200 tables) would be a ribbon: wrap it into
    // several stacked sub-columns so the picture stays roughly square.
    d.m_boxes.resize(n);
    double x = kMargin;
    double width = 0;
    double height = 0;
    for (int l = 0; l < layers; ++l) {
        const auto &col = columns[l];
        double total = 0;
        for (const int t : col)
            total += boxHeight(d.m_tables[t]) + kRowGap;
        const int wrap = std::clamp(static_cast<int>(std::ceil(std::sqrt(total / 900.0))), 1, 12);
        const double target = total / wrap;
        int sub = 0;
        double y = kMargin;
        double acc = 0;
        for (const int t : col) {
            if (acc >= target && sub < wrap - 1) {
                ++sub;
                y = kMargin;
                acc = 0;
            }
            const double h = boxHeight(d.m_tables[t]);
            d.m_boxes[t] = { QRectF(x + sub * (kBoxWidth + kColumnGap / 2), y, kBoxWidth, h), l };
            y += h + kRowGap;
            acc += h + kRowGap;
            height = std::max(height, y);
        }
        x += wrap * kBoxWidth + (wrap - 1) * kColumnGap / 2 + kColumnGap;
        width = x - kColumnGap;
    }
    d.m_size = n == 0 ? QSizeF(2 * kMargin, 2 * kMargin)
                      : QSizeF(width + kMargin, height + kMargin - kRowGap);

    for (const Pair &p : std::as_const(pairs)) {
        if (p.from == p.to)
            continue; // a self reference is in the list, not drawn as a loop
        const bool dup = std::ranges::any_of(
            d.m_edges, [&](const ErEdge &e) { return e.from == p.from && e.to == p.to; });
        if (dup)
            continue;
        const QRectF a = d.m_boxes[p.from].rect;
        const QRectF b = d.m_boxes[p.to].rect;
        ErEdge e;
        e.from = p.from;
        e.to = p.to;
        if (a.right() <= b.left()) {
            e.start = QPointF(a.right(), a.center().y());
            e.end = QPointF(b.left(), b.center().y());
        } else if (b.right() <= a.left()) {
            e.start = QPointF(a.left(), a.center().y());
            e.end = QPointF(b.right(), b.center().y());
        } else if (a.bottom() <= b.top()) {
            e.start = QPointF(a.center().x(), a.bottom());
            e.end = QPointF(b.center().x(), b.top());
        } else {
            e.start = QPointF(a.center().x(), a.top());
            e.end = QPointF(b.center().x(), b.bottom());
        }
        d.m_edges.append(e);
    }
    return d;
}

QString ErDiagram::describeTable(int index) const
{
    if (index < 0 || index >= m_tables.size())
        return {};
    const ErTable &t = m_tables[index];
    QStringList pk;
    for (const ErColumn &c : t.columns)
        if (c.primaryKey)
            pk.append(c.name);
    QStringList refs;
    QStringList by;
    for (const ErRelation &r : m_relations) {
        if (r.fromTable == t.name && r.toTable != t.name && !refs.contains(r.toTable))
            refs.append(r.toTable);
        if (r.toTable == t.name && r.fromTable != t.name && !by.contains(r.fromTable))
            by.append(r.fromTable);
    }
    const QString sep = QStringLiteral(", ");
    QStringList parts;
    parts.append(t.name + QStringLiteral(": ")
                 + tr("%n column(s)", nullptr, static_cast<int>(t.columns.size())));
    if (!pk.isEmpty())
        parts.append(tr("primary key %1").arg(pk.join(sep)));
    if (!refs.isEmpty())
        parts.append(tr("references %1").arg(refs.join(sep)));
    if (!by.isEmpty())
        parts.append(tr("referenced by %1").arg(by.join(sep)));
    return parts.join(sep);
}

QString ErDiagram::describeRelation(int index) const
{
    if (index < 0 || index >= m_relations.size())
        return {};
    const ErRelation &r = m_relations[index];
    const QString sep = QStringLiteral(", ");
    return tr("%1 (%2) references %3 (%4)")
        .arg(r.fromTable, r.fromColumns.join(sep), r.toTable, r.toColumns.join(sep));
}

QVariantList ErDiagram::tableList() const
{
    QVariantList list;
    for (int i = 0; i < m_tables.size(); ++i) {
        const ErTable &t = m_tables[i];
        QVariantList cols;
        for (const ErColumn &c : t.columns) {
            QString text = c.name + QLatin1Char(' ') + c.type;
            if (c.primaryKey)
                text += QStringLiteral(", ") + tr("primary key");
            if (c.foreignKey)
                text += QStringLiteral(", ") + tr("foreign key");
            cols.append(QVariantMap { { QStringLiteral("name"), c.name },
                                      { QStringLiteral("type"), c.type },
                                      { QStringLiteral("primaryKey"), c.primaryKey },
                                      { QStringLiteral("foreignKey"), c.foreignKey },
                                      { QStringLiteral("text"), text } });
        }
        const QRectF r = m_boxes.value(i).rect;
        const int shown = shownRows(t);
        list.append(
            QVariantMap { { QStringLiteral("name"), t.name },
                          { QStringLiteral("text"), describeTable(i) },
                          { QStringLiteral("columns"), cols },
                          { QStringLiteral("shownColumns"), QVariant(cols.mid(0, shown)) },
                          { QStringLiteral("hidden"), static_cast<int>(cols.size()) - shown },
                          { QStringLiteral("x"), r.x() },
                          { QStringLiteral("y"), r.y() },
                          { QStringLiteral("width"), r.width() },
                          { QStringLiteral("height"), r.height() } });
    }
    return list;
}

QVariantList ErDiagram::relationList() const
{
    QVariantList list;
    for (int i = 0; i < m_relations.size(); ++i) {
        const ErRelation &r = m_relations[i];
        list.append(QVariantMap {
            { QStringLiteral("name"), r.name },
            { QStringLiteral("text"), describeRelation(i) },
            { QStringLiteral("from"), r.fromTable },
            { QStringLiteral("to"), r.toTable },
            { QStringLiteral("drawn"), indexOf(r.fromTable) >= 0 && indexOf(r.toTable) >= 0 } });
    }
    return list;
}

QVariantList ErDiagram::edgeList() const
{
    QVariantList list;
    for (const ErEdge &e : m_edges)
        list.append(QVariantMap { { QStringLiteral("x1"), e.start.x() },
                                  { QStringLiteral("y1"), e.start.y() },
                                  { QStringLiteral("x2"), e.end.x() },
                                  { QStringLiteral("y2"), e.end.y() } });
    return list;
}

QString ErDiagram::toSvg() const
{
    QString s;
    const auto num = [](double v) { return QString::number(v, 'f', 1); };
    s += QStringLiteral("<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                        "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"%1\" height=\"%2\" "
                        "viewBox=\"0 0 %1 %2\" font-family=\"sans-serif\" font-size=\"12\">\n")
             .arg(num(m_size.width()), num(m_size.height()));
    s += QStringLiteral("<rect width=\"100%\" height=\"100%\" fill=\"#ffffff\"/>\n");
    for (const ErEdge &e : m_edges)
        s += QStringLiteral("<line x1=\"%1\" y1=\"%2\" x2=\"%3\" y2=\"%4\" stroke=\"#555555\" "
                            "stroke-width=\"1.5\"/>\n")
                 .arg(num(e.start.x()), num(e.start.y()), num(e.end.x()), num(e.end.y()));
    for (int i = 0; i < m_tables.size(); ++i) {
        const ErTable &t = m_tables[i];
        const QRectF r = m_boxes[i].rect;
        s += QStringLiteral("<g><title>%1</title>\n").arg(escapeXml(describeTable(i)));
        s += QStringLiteral("<rect x=\"%1\" y=\"%2\" width=\"%3\" height=\"%4\" fill=\"#f7f7f7\" "
                            "stroke=\"#333333\"/>\n")
                 .arg(num(r.x()), num(r.y()), num(r.width()), num(r.height()));
        s += QStringLiteral("<rect x=\"%1\" y=\"%2\" width=\"%3\" height=\"%4\" fill=\"#dde3ee\" "
                            "stroke=\"#333333\"/>\n")
                 .arg(num(r.x()), num(r.y()), num(r.width()), num(kHeaderHeight));
        s += QStringLiteral("<text x=\"%1\" y=\"%2\" font-weight=\"bold\">%3</text>\n")
                 .arg(num(r.x() + 8), num(r.y() + 18), escapeXml(t.name));
        const int shown = shownRows(t);
        for (int c = 0; c < shown; ++c) {
            const ErColumn &col = t.columns[c];
            const double y = r.y() + kHeaderHeight + (c + 1) * kRowHeight - 4;
            const QString mark = col.primaryKey ? QStringLiteral("PK ")
                : col.foreignKey                ? QStringLiteral("FK ")
                                                : QString();
            s += QStringLiteral("<text x=\"%1\" y=\"%2\">%3%4</text>\n")
                     .arg(num(r.x() + 8), num(y), escapeXml(mark), escapeXml(col.name));
            s += QStringLiteral("<text x=\"%1\" y=\"%2\" text-anchor=\"end\" "
                                "fill=\"#666666\">%3</text>\n")
                     .arg(num(r.right() - 8), num(y), escapeXml(col.type));
        }
        if (t.columns.size() > shown) {
            const double y = r.y() + kHeaderHeight + (shown + 1) * kRowHeight - 4;
            s += QStringLiteral("<text x=\"%1\" y=\"%2\" fill=\"#666666\">+%3</text>\n")
                     .arg(num(r.x() + 8), num(y), QString::number(t.columns.size() - shown));
        }
        s += QStringLiteral("</g>\n");
    }
    s += QStringLiteral("</svg>\n");
    return s;
}

} // namespace quarry::ui
