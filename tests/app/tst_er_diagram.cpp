#include "ui/er_diagram.h"

#include <QElapsedTimer>
#include <QtTest>

using namespace quarry::ui;

namespace {

ErTable table(const QString &name, int columns = 3)
{
    ErTable t;
    t.name = name;
    for (int i = 0; i < columns; ++i)
        t.columns.append({ i == 0 ? QStringLiteral("id") : QStringLiteral("c%1").arg(i),
                           QStringLiteral("int"), i == 0, false });
    return t;
}

ErRelation relation(const QString &from, const QString &to)
{
    return { from + QStringLiteral("_fk"), from, { QStringLiteral("c1") }, to,
             { QStringLiteral("id") } };
}

} // namespace

// The layout and the text equivalents of the ER diagram (H29): no window needed.
class TstErDiagram : public QObject
{
    Q_OBJECT

private slots:
    void referencedTablesGoToTheRight()
    {
        const auto d = ErDiagram::build({ table("items"), table("orders"), table("customers") },
                                        { relation("items", "orders"),
                                          relation("orders", "customers") });
        QCOMPARE(d.tables().size(), 3);
        QCOMPARE(d.boxes()[d.indexOf("items")].layer, 0);
        QCOMPARE(d.boxes()[d.indexOf("orders")].layer, 1);
        QCOMPARE(d.boxes()[d.indexOf("customers")].layer, 2);
        QCOMPARE(d.edges().size(), 2);
        for (const ErEdge &e : d.edges())
            QVERIFY(e.start.x() < e.end.x());
    }

    void boxesNeverOverlap()
    {
        QList<ErTable> tables;
        QList<ErRelation> rels;
        for (int i = 0; i < 60; ++i) {
            tables.append(table(QStringLiteral("t%1").arg(i), 1 + i % 20));
            if (i > 0 && i % 3 != 0)
                rels.append(relation(QStringLiteral("t%1").arg(i),
                                     QStringLiteral("t%1").arg(i / 2)));
        }
        const auto d = ErDiagram::build(tables, rels);
        for (int a = 0; a < d.boxes().size(); ++a) {
            QVERIFY(QRectF(QPointF(0, 0), d.size()).contains(d.boxes()[a].rect));
            for (int b = a + 1; b < d.boxes().size(); ++b)
                QVERIFY2(!d.boxes()[a].rect.intersects(d.boxes()[b].rect),
                         qPrintable(QStringLiteral("%1 overlaps %2").arg(a).arg(b)));
        }
    }

    void cyclesAndSelfReferencesTerminate()
    {
        const auto d = ErDiagram::build({ table("a"), table("b"), table("c") },
                                        { relation("a", "b"), relation("b", "c"),
                                          relation("c", "a"), relation("a", "a") });
        QCOMPARE(d.boxes().size(), 3);
        // The self reference is in the list but not drawn as an edge.
        QCOMPARE(d.relationList().size(), 4);
        for (const ErEdge &e : d.edges())
            QVERIFY(e.from != e.to);
    }

    void aRelationOutsideTheSelectionIsListedNotDrawn()
    {
        const auto d = ErDiagram::build({ table("orders") }, { relation("orders", "customers") });
        QVERIFY(d.edges().isEmpty());
        const QVariantList rels = d.relationList();
        QCOMPARE(rels.size(), 1);
        QVERIFY(!rels[0].toMap().value("drawn").toBool());
        QCOMPARE(rels[0].toMap().value("text").toString(),
                 QString("orders (c1) references customers (id)"));
    }

    void emptyDiagramHasASize()
    {
        const auto d = ErDiagram::build({}, {});
        QVERIFY(d.size().width() > 0);
        QVERIFY(d.tableList().isEmpty());
        QVERIFY(d.toSvg().contains("<svg"));
    }

    void textEquivalent()
    {
        const auto d = ErDiagram::build({ table("orders"), table("customers") },
                                        { relation("orders", "customers") });
        const QString orders = d.describeTable(d.indexOf("orders"));
        QVERIFY(orders.startsWith("orders: "));
        QVERIFY(orders.contains("primary key id"));
        QVERIFY(orders.contains("references customers"));
        QVERIFY(d.describeTable(d.indexOf("customers")).contains("referenced by orders"));
        QCOMPARE(d.describeTable(99), QString());
        QCOMPARE(d.describeRelation(-1), QString());
    }

    void manyColumnsAreSummarised()
    {
        const auto d = ErDiagram::build({ table("wide", 40) }, {});
        const QVariantMap t = d.tableList()[0].toMap();
        QCOMPARE(t.value("columns").toList().size(), 40);
        QCOMPARE(t.value("shownColumns").toList().size(), ErDiagram::kMaxRows);
        QCOMPARE(t.value("hidden").toInt(), 40 - ErDiagram::kMaxRows);
    }

    void svgIsWellFormedAndEscaped()
    {
        ErTable t = table("a<b&\"c\"");
        const auto d = ErDiagram::build({ t, table("other") }, { relation("a<b&\"c\"", "other") });
        const QString svg = d.toSvg();
        QVERIFY(svg.contains("a&lt;b&amp;&quot;c&quot;"));
        QVERIFY(!svg.contains("a<b"));
        QXmlStreamReader xml(svg);
        int lines = 0;
        int groups = 0;
        while (!xml.atEnd()) {
            if (xml.readNext() == QXmlStreamReader::StartElement) {
                lines += xml.name() == u"line";
                groups += xml.name() == u"g";
            }
        }
        QVERIFY2(!xml.hasError(), qPrintable(xml.errorString()));
        QCOMPARE(lines, 1);
        QCOMPARE(groups, 2);
    }

    void twoHundredTablesLayOutFast()
    {
        QList<ErTable> tables;
        QList<ErRelation> rels;
        for (int i = 0; i < 200; ++i) {
            tables.append(table(QStringLiteral("t%1").arg(i), 8));
            if (i > 0)
                rels.append(relation(QStringLiteral("t%1").arg(i),
                                     QStringLiteral("t%1").arg((i * 7) % i)));
        }
        QElapsedTimer timer;
        timer.start();
        const auto d = ErDiagram::build(tables, rels);
        const qint64 ms = timer.elapsed();
        QCOMPARE(d.tableList().size(), 200);
        QVERIFY2(ms < 500, qPrintable(QStringLiteral("layout took %1 ms").arg(ms)));
        // Roughly square, not a ribbon, for a schema with few chains.
        QVERIFY(d.size().width() < 40 * d.size().height());
    }
};

QTEST_APPLESS_MAIN(TstErDiagram)
#include "tst_er_diagram.moc"
