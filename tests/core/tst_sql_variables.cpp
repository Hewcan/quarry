#include <quarry/provider_api.h>
#include <quarry/sql_safety.h>
#include <quarry/sql_variables.h>

#include <QtTest>

using namespace quarry;
using namespace Qt::StringLiterals;

namespace {

class FakeDialect : public ISqlDialect
{
public:
    QString quoteIdentifier(QStringView s) const override { return u"\"%1\""_s.arg(s); }
    QString quoteLiteral(QStringView s) const override
    {
        return u"'%1'"_s.arg(s.toString().replace(u"'"_s, u"''"_s));
    }
    QString highlightingDefinition() const override { return {}; }
    QStringList keywords() const override { return {}; }
    QStringList builtinFunctions() const override { return {}; }
    std::vector<StatementRange> splitStatements(QStringView) const override { return {}; }
    QString limitClause(qint64, qint64) const override { return {}; }
    QString placeholder(int index) const override { return u"$"_s + QString::number(index); }
    QString qualifiedName(const ObjectPath &) const override { return {}; }
    std::optional<QString> rowIdentifier() const override { return std::nullopt; }
};

} // namespace

class TstSqlVariables : public QObject
{
    Q_OBJECT

private slots:
    void names_data()
    {
        QTest::addColumn<QString>("sql");
        QTest::addColumn<QStringList>("expected");
        QTest::newRow("colon") << u"SELECT * FROM t WHERE id = :id"_s << QStringList { u"id"_s };
        QTest::newRow("braced") << u"SELECT ${a}, ${b}"_s << QStringList { u"a"_s, u"b"_s };
        QTest::newRow("repeated") << u"SELECT :a, :b, :a"_s << QStringList { u"a"_s, u"b"_s };
        QTest::newRow("string") << u"SELECT ':a', '${b}'"_s << QStringList {};
        QTest::newRow("escaped-quote") << u"SELECT 'it''s :a' || :b"_s << QStringList { u"b"_s };
        QTest::newRow("line-comment") << u"SELECT 1 -- :a\n, :b"_s << QStringList { u"b"_s };
        QTest::newRow("block-comment") << u"SELECT /* ${a} :b */ 1"_s << QStringList {};
        QTest::newRow("quoted-ident") << u"SELECT \":a\" FROM `:b`"_s << QStringList {};
        QTest::newRow("dollar-body") << u"SELECT $$ :a ${b} $$, :c"_s << QStringList { u"c"_s };
        QTest::newRow("cast") << u"SELECT x::int, y::text"_s << QStringList {};
        QTest::newRow("cast-then-var") << u"SELECT :a::int"_s << QStringList { u"a"_s };
        QTest::newRow("time") << u"SELECT '12:30', 12:30"_s << QStringList {};
        QTest::newRow("positional") << u"SELECT $1, ? FROM t"_s << QStringList {};
        QTest::newRow("lone-colon") << u"SELECT : , :1, ${}"_s << QStringList {};
        QTest::newRow("unclosed-brace") << u"SELECT ${a"_s << QStringList {};
        QTest::newRow("underscore")
            << u"SELECT :_x1, ${_y2}"_s << QStringList { u"_x1"_s, u"_y2"_s };
    }
    void names()
    {
        QFETCH(QString, sql);
        QFETCH(QStringList, expected);
        QCOMPARE(SqlVariables::names(sql), expected);
    }

    void mysqlStringsAndComments()
    {
        const QString sql = u"SELECT 'it\\'s :a', \"say \\\"${b}\\\"\", :c # :d"_s;
        QCOMPARE(SqlVariables::names(sql, true), QStringList { u"c"_s });
        // Elsewhere the backslash is a plain character: the string ends right after it.
        QCOMPARE(SqlVariables::names(u"SELECT 'C:\\', :c"_s), QStringList { u"c"_s });
        FakeDialect d;
        const auto r = SqlVariables::resolve(u"SELECT 'it\\'s ? :a', :c"_s, { { u"c"_s, 1 } }, d,
                                             true, true);
        QCOMPARE(r.sql, u"SELECT 'it\\'s ? :a', $1"_s);
    }

    void findPositions()
    {
        const QString sql = u"a = :x AND b = ${y}"_s;
        const auto refs = SqlVariables::find(sql);
        QCOMPARE(refs.size(), 2);
        QCOMPARE(sql.mid(refs[0].begin, refs[0].end - refs[0].begin), u":x"_s);
        QVERIFY(!refs[0].braced);
        QCOMPARE(sql.mid(refs[1].begin, refs[1].end - refs[1].begin), u"${y}"_s);
        QVERIFY(refs[1].braced);
    }

    void resolveParameters()
    {
        FakeDialect d;
        const QHash<QString, QVariant> v { { u"a"_s, 5 }, { u"b"_s, u"x"_s } };
        const auto r = SqlVariables::resolve(u"SELECT ':a' , :a, ${b} -- :a"_s, v, d, true);
        QVERIFY(r.missing.isEmpty());
        QCOMPARE(r.sql, u"SELECT ':a' , $1, $2 -- :a"_s);
        QCOMPARE(r.parameters, (QVariantList { 5, u"x"_s }));
    }

    void resolveLiterals()
    {
        FakeDialect d;
        const QHash<QString, QVariant> v {
            { u"n"_s, 7 }, { u"s"_s, u"o'brien"_s }, { u"z"_s, QVariant() }, { u"t"_s, true }
        };
        const auto r = SqlVariables::resolve(u"VALUES (:n, ${s}, :z, :t, ':n')"_s, v, d, false);
        QCOMPARE(r.sql, u"VALUES (7, 'o''brien', NULL, TRUE, ':n')"_s);
        QVERIFY(r.parameters.isEmpty());
    }

    void injectionStaysInsideLiteral()
    {
        FakeDialect d;
        const QHash<QString, QVariant> v { { u"s"_s, u"x'; DROP TABLE t; --"_s } };
        const auto r = SqlVariables::resolve(u"SELECT :s"_s, v, d, false);
        QCOMPARE(r.sql, u"SELECT 'x''; DROP TABLE t; --'"_s);
    }

    void negativeNumberIsNotAComment()
    {
        FakeDialect d;
        const auto r
            = SqlVariables::resolve(u"WHERE a = b-:x AND c = 1"_s, { { u"x"_s, -5 } }, d, false);
        QCOMPARE(r.sql, u"WHERE a = b-(-5) AND c = 1"_s);
    }

    void numericKinds()
    {
        FakeDialect d;
        const QHash<QString, QVariant> v { { u"f"_s, 1.5f },
                                           { u"s"_s, short(3) },
                                           { u"n"_s, std::numeric_limits<double>::quiet_NaN() } };
        const auto r = SqlVariables::resolve(u":f :s :n"_s, v, d, false);
        QCOMPARE(r.sql, u"1.5 3 'nan'"_s);
    }

    void nativeMarkersForceLiterals()
    {
        FakeDialect d;
        const auto r = SqlVariables::resolve(u"SELECT $1, :a"_s, { { u"a"_s, 2 } }, d, true);
        QCOMPARE(r.sql, u"SELECT $1, 2"_s);
        QVERIFY(r.parameters.isEmpty());
        const auto q = SqlVariables::resolve(u"SELECT ?, :a"_s, { { u"a"_s, 2 } }, d, true);
        QVERIFY(q.parameters.isEmpty());
        // A `?` inside a string is not a native marker.
        const auto s = SqlVariables::resolve(u"SELECT '?', :a"_s, { { u"a"_s, 2 } }, d, true);
        QCOMPARE(s.parameters.size(), 1);
    }

    void adjacentMarkers()
    {
        QCOMPARE(SqlVariables::names(u"SELECT :a${b}, ${c}${d}"_s),
                 (QStringList { u"a"_s, u"b"_s, u"c"_s, u"d"_s }));
    }

    void missingLeavesTextUntouched()
    {
        FakeDialect d;
        const QString sql = u"SELECT :a, :b, :a"_s;
        const auto r = SqlVariables::resolve(sql, { { u"b"_s, 1 } }, d, true);
        QCOMPARE(r.missing, QStringList { u"a"_s });
        QCOMPARE(r.sql, sql);
        QVERIFY(r.parameters.isEmpty());
    }

    void safetySeesResolvedStatement()
    {
        FakeDialect d;
        // The marker hides nothing from SqlSafety once resolved; a resolved text is what it checks.
        const auto r = SqlVariables::resolve(u"DELETE FROM t WHERE id = :id"_s, { { u"id"_s, 1 } },
                                             d, false);
        QCOMPARE(r.sql, u"DELETE FROM t WHERE id = 1"_s);
        QCOMPARE(SqlSafety::check(r.sql, false), SqlRisk::None);
        const auto bare
            = SqlVariables::resolve(u"DELETE FROM ${tbl}"_s, { { u"tbl"_s, u"t"_s } }, d, false);
        QCOMPARE(bare.sql, u"DELETE FROM 't'"_s);
        QCOMPARE(SqlSafety::check(bare.sql, false), SqlRisk::DeleteWithoutWhere);
    }
};

QTEST_APPLESS_MAIN(TstSqlVariables)
#include "tst_sql_variables.moc"
