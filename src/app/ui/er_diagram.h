#pragma once

#include <QList>
#include <QPointF>
#include <QRectF>
#include <QSizeF>
#include <QString>
#include <QStringList>
#include <QVariantList>

namespace quarry::ui {

// The read-only ER diagram of H29 (ROADMAP): tables with their columns and the foreign keys that
// join them, laid out and ready to draw or to write as SVG. Pure data and geometry (no session, no
// QtQuick), so the layout is tested without a window. The same data feeds the accessible list
// (tables and relations as text), because a canvas is not navigable with a keyboard or a reader.
struct ErColumn
{
    QString name;
    QString type;
    bool primaryKey = false;
    bool foreignKey = false;
};

struct ErTable
{
    QString name;
    QList<ErColumn> columns;
};

struct ErRelation
{
    QString name;
    QString fromTable; // the table that holds the foreign key
    QStringList fromColumns;
    QString toTable; // the table it points to
    QStringList toColumns;
};

struct ErBox
{
    QRectF rect;
    int layer = 0;
};

struct ErEdge
{
    int from = -1; // index into tables()
    int to = -1;
    QPointF start;
    QPointF end;
};

class ErDiagram
{
public:
    // Box metrics in diagram units; the view scales them with its zoom. Fixed row heights make the
    // layout independent of fonts, so it is deterministic and testable.
    static constexpr double kBoxWidth = 200;
    static constexpr double kHeaderHeight = 28;
    static constexpr double kRowHeight = 18;
    static constexpr double kColumnGap = 80;
    static constexpr double kRowGap = 24;
    static constexpr double kMargin = 24;
    static constexpr double kPadding = 8; // inside a box, left and right
    // Columns drawn per box; the rest is summarised as "+N more" (the list has them all).
    static constexpr int kMaxRows = 12;

    ErDiagram() = default;
    // Lays out `tables` (their order is kept in tables()). A relation that names a table not in the
    // list (a foreign key out of the selection) is kept in relations() but is not drawn.
    // shortcut: layered layout with one barycenter sweep, not a full crossing minimisation; do
    // better if real schemas show unreadable crossings.
    static ErDiagram build(QList<ErTable> tables, QList<ErRelation> relations);

    const QList<ErTable> &tables() const { return m_tables; }
    const QList<ErRelation> &relations() const { return m_relations; }
    const QList<ErBox> &boxes() const { return m_boxes; }
    const QList<ErEdge> &edges() const { return m_edges; }
    QSizeF size() const { return m_size; }
    int indexOf(const QString &table) const;
    // Height of the box of a table (header + shown rows + the "more" row).
    static double boxHeight(const ErTable &table);

    // One line per table for the screen reader and the keyboard list:
    // "orders: 5 columns, primary key id, references customers, referenced by items".
    QString describeTable(int index) const;
    // "orders (customer_id) references customers (id)".
    QString describeRelation(int index) const;
    // [{name, text, columns: [{name, type, primaryKey, foreignKey, text}], shownColumns, hidden,
    //   x, y, width, height}] and [{name, text, from, to, drawn}] for QML.
    QVariantList tableList() const;
    QVariantList relationList() const;
    // Edges as flat segments for the canvas: [{x1, y1, x2, y2}].
    QVariantList edgeList() const;

    // The whole diagram as an SVG document (text, so it stays sharp and searchable).
    QString toSvg() const;

private:
    QList<ErTable> m_tables;
    QList<ErRelation> m_relations;
    QList<ErBox> m_boxes;
    QList<ErEdge> m_edges;
    QSizeF m_size;
};

} // namespace quarry::ui
