#include "ui/result_table_model.h"

#include <QQuickItem>
#include <QQuickView>
#include <QtTest>

#include <memory>

using namespace quarry;
using namespace quarry::ui;

// Shift + wheel over the real QuarryGrid.qml and TransposedGrid.qml (ShiftWheelScroll.qml).
class TstShiftWheelScroll : public QObject
{
    Q_OBJECT

private slots:
    void scrollsSideways_data()
    {
        QTest::addColumn<bool>("transposed"); // one line per field and one column per record
        QTest::addColumn<int>("rows");
        QTest::addColumn<int>("columns");
        QTest::addColumn<bool>("overEmptyRows");
        QTest::newRow("grid, over a cell") << false << 100 << 40 << false;
        QTest::newRow("grid, below the rows") << false << 1 << 40 << true;
        QTest::newRow("record view, over a cell") << true << 40 << 100 << false;
        QTest::newRow("record view, below the fields") << true << 40 << 1 << true;
    }

    void scrollsSideways()
    {
        QFETCH(const bool, transposed);
        QFETCH(const int, rows);
        QFETCH(const int, columns);
        QFETCH(const bool, overEmptyRows);

        ResultTableModel model;
        std::vector<ColumnInfo> info;
        auto batch = std::make_shared<ResultBatch>();
        batch->rowCount = rows;
        batch->columns.resize(static_cast<size_t>(columns));
        for (auto &column : batch->columns) {
            const QString name = QStringLiteral("column_%1").arg(info.size());
            info.push_back({ name, ValueType::Int64, QStringLiteral("integer"), false, {} });
            for (int r = 0; r < rows; ++r)
                column.append(static_cast<int64_t>(r));
        }
        model.begin(info);
        model.append(batch);
        QTRY_COMPARE(model.rows(), rows);

        QQuickView view;
        view.setResizeMode(QQuickView::SizeRootObjectToView);
        view.resize(600, 400);
        QVariantMap properties;
        properties.insert(QStringLiteral("results"), QVariant::fromValue<QObject *>(&model));
        if (transposed)
            properties.insert(QStringLiteral("endRow"), rows - 1);
        view.setInitialProperties(properties);
        const QString folder = QStringLiteral(QUARRY_APP_QML_DIR);
        const QString file = transposed ? QStringLiteral("/TransposedGrid.qml")
                                        : QStringLiteral("/QuarryGrid.qml");
        view.setSource(QUrl::fromLocalFile(folder + file));
        QCOMPARE(view.status(), QQuickView::Ready);
        view.show();
        QVERIFY(QTest::qWaitForWindowExposed(&view));

        const QQuickItem *root = view.rootObject();
        auto *table = root->property("tableView").value<QQuickItem *>();
        auto *header = root->property(transposed ? "headerRow" : "header").value<QQuickItem *>();
        QVERIFY(table != nullptr);
        QVERIFY(header != nullptr);
        const auto real = [&](const char *name) { return table->property(name).toReal(); };
        QTRY_VERIFY(real("contentWidth") > table->width());
        const double headerStart = header->x();
        const double rowHeight = root->property("rowHeight").toReal();
        QCOMPARE(real("contentHeight") < rowHeight * 3, overEmptyRows);
        const double y = rowHeight * (overEmptyRows ? 3.5 : 0.5);
        const QPointF at = table->mapToScene({ table->width() / 2, y });
        const auto wheel = [&](QPoint delta, Qt::KeyboardModifiers modifiers) {
            QTest::wheelEvent(&view, at, delta, {}, modifiers);
        };

        wheel({ 0, 120 }, Qt::ShiftModifier);
        QCOMPARE(real("contentX"), 0.0); // up at the left edge stays there
        wheel({ 0, -120 }, Qt::ShiftModifier);
        QVERIFY(real("contentX") > 0); // down goes right, and only right
        QCOMPARE(real("contentY"), 0.0);
        QCOMPARE(header->x(), headerStart - real("contentX"));
        wheel({ 0, 120 }, Qt::ShiftModifier);
        QCOMPARE(real("contentX"), 0.0);

        wheel({ 0, -120 * 200 }, Qt::ShiftModifier); // past the last column
        const double end = real("originX") + real("contentWidth") + real("rightMargin");
        QCOMPARE(real("contentX"), end - table->width());
        QCOMPARE(header->x(), headerStart - real("contentX"));
        wheel({ 0, 120 * 200 }, Qt::ShiftModifier);
        QCOMPARE(real("contentX"), 0.0);

        // macOS sends Shift + wheel with the axes already swapped, and a touchpad moves sideways
        // without Shift: the same direction in both, not turned around.
        for (const auto modifiers : { Qt::ShiftModifier, Qt::NoModifier }) {
            QTest::qWait(200); // the handler of the last wheel lets go
            wheel({ -120, 0 }, modifiers);
            QTRY_VERIFY(real("contentX") > 0);
            QTRY_VERIFY(!table->property("moving").toBool());
            wheel({ 1200, 0 }, modifiers);
            QTRY_COMPARE(real("contentX"), 0.0);
            QTRY_VERIFY(!table->property("moving").toBool());
        }

        // Without Shift the wheel still scrolls down.
        if (!overEmptyRows) {
            wheel({ 0, -120 }, Qt::NoModifier);
            QTRY_VERIFY(real("contentY") > 0);
            QCOMPARE(real("contentX"), 0.0);
        }
    }
};

QTEST_MAIN(TstShiftWheelScroll)
#include "tst_shift_wheel_scroll.moc"
