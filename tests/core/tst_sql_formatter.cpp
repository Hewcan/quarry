#include "sql_lexer.h"

#include <quarry/sql_formatter.h>

#include <QtTest>

#include <random>

using namespace quarry;
using namespace Qt::StringLiterals;

namespace {

// Every token (comments included) as "kind:text", the thing formatting must not change.
QStringList tokensOf(const QString &sql)
{
    QStringList out;
    SqlLexer lexer(sql, true);
    for (SqlLexer::Token t = lexer.next(); t.kind != SqlLexer::Kind::End; t = lexer.next()) {
        out << QString::number(int(t.kind)) + u':' + t.text.toString();
    }
    return out;
}

} // namespace

class TstSqlFormatter : public QObject
{
    Q_OBJECT

private slots:
    void basicLayout()
    {
        const QString out = formatSql(u"select a,b from t where x=1 and y=2 order by a"_s);
        QCOMPARE(out, u"select a,\n    b\nfrom t\nwhere x=1\n    and y=2\norder by a"_s);
    }

    void commasGetASpace()
    {
        QCOMPARE(formatSql(u"select f(a ,b) , c"_s), u"select f(a, b),\n    c"_s);
    }

    void joinsAndSubqueries()
    {
        const QString out = formatSql(
            u"select * from a left outer join b on a.id=b.id where a.x in (select x from c where c.y = 1)"_s);
        QCOMPARE(out,
                 u"select *\nfrom a\nleft outer join b on a.id=b.id\nwhere a.x in (\n"
                 "    select x\n    from c\n    where c.y = 1\n)"_s);
    }

    void betweenKeepsItsAnd()
    {
        QCOMPARE(formatSql(u"select 1 where a between 1 and 2 and b = 3"_s),
                 u"select 1\nwhere a between 1 and 2\n    and b = 3"_s);
    }

    void leftFunctionIsNotAJoin()
    {
        QCOMPARE(formatSql(u"select left(a, 2) from t"_s), u"select left(a, 2)\nfrom t"_s);
    }

    void statementsAreSeparatedByABlankLine()
    {
        QCOMPARE(formatSql(u"select 1;select 2;"_s), u"select 1;\n\nselect 2;"_s);
    }

    void commentsSurvive()
    {
        const QString sql
            = u"select a, -- first\nb /* two */ from t -- end\n/* own line */\nwhere x = 1"_s;
        const QString out = formatSql(sql);
        QCOMPARE(tokensOf(out), tokensOf(sql));
        QVERIFY(out.contains(u"-- first\n"_s));
        QVERIFY(out.contains(u"/* two */"_s));
        QCOMPARE(formatSql(out), out);
    }

    void stringsAndDollarBodiesAreVerbatim()
    {
        const QString sql
            = u"create function f() returns int as $$ select  1 ;\n  -- not a comment to touch\n $$ language sql; select 'a  ,  b' , \"x  y\", E'it\\'s'"_s;
        const QString out = formatSql(sql);
        QCOMPARE(tokensOf(out), tokensOf(sql));
        QVERIFY(out.contains(u"$$ select  1 ;\n  -- not a comment to touch\n $$"_s));
        QVERIFY(out.contains(u"'a  ,  b'"_s));
    }

    void operatorsAreNotSplit()
    {
        const QString out = formatSql(u"select a<=b, c<>d, e::int, 1.5 from t"_s);
        QVERIFY(out.contains(u"a<=b"_s));
        QVERIFY(out.contains(u"c<>d"_s));
        QVERIFY(out.contains(u"e::int"_s));
        QVERIFY(out.contains(u"1.5"_s));
    }

    void emptyAndBlank()
    {
        QCOMPARE(formatSql(QString()), QString());
        QCOMPARE(formatSql(u"  \n "_s), QString());
    }

    void leadingCommentDoesNotIndent()
    {
        QCOMPARE(formatSql(u"-- hi\nselect 1"_s), u"-- hi\nselect 1"_s);
    }

    void indentWidthOption()
    {
        SqlFormatOptions o;
        o.indentWidth = 2;
        QCOMPARE(formatSql(u"select a,b"_s, o), u"select a,\n  b"_s);
    }

    // Property: for a pile of fragments glued at random, formatting keeps every token and
    // formatting twice equals formatting once.
    void propertyIdempotentAndTokenPreserving()
    {
        const QStringList pieces = {
            u"select"_s,
            u"from"_s,
            u"where"_s,
            u"and"_s,
            u"or"_s,
            u"between"_s,
            u"join"_s,
            u"left"_s,
            u"outer"_s,
            u"on"_s,
            u"group by"_s,
            u"order by"_s,
            u"having"_s,
            u"limit"_s,
            u"union all"_s,
            u"values"_s,
            u"insert into"_s,
            u"update"_s,
            u"set"_s,
            u"with"_s,
            u"as"_s,
            u"case when"_s,
            u"then"_s,
            u"end"_s,
            u"("_s,
            u")"_s,
            u"("_s,
            u"(select"_s,
            u","_s,
            u","_s,
            u";"_s,
            u"="_s,
            u"<"_s,
            u">"_s,
            u"-"_s,
            u"."_s,
            u"::"_s,
            u"a"_s,
            u"b1"_s,
            u"1"_s,
            u"2.5"_s,
            u"$1"_s,
            u"'str, ing'"_s,
            u"'it''s'"_s,
            u"\"Q id\""_s,
            u"[br ket]"_s,
            u"$$ body ; -- x\n $$"_s,
            u"$t$ a $$ b $t$"_s,
            u"-- line comment\n"_s,
            u"-- tail"_s,
            u"/* block */"_s,
            u"/* a\n b */"_s,
            u"/* /* nested */ */"_s,
            u"E'x\\'y'"_s,
            u"`mysql`"_s,
            u"*"_s,
            u"/"_s,
            u"--"_s,
            u"/*"_s,
            u"'open"_s,
        };
        const QStringList seps = { u" "_s, u" "_s, u"  "_s, u"\n"_s, u"\r\n"_s, u"\t"_s, u""_s };
        std::mt19937 rng(12345);
        for (int iter = 0; iter < 3000; ++iter) {
            QString sql;
            const int n = int(rng() % 30) + 1;
            for (int k = 0; k < n; ++k) {
                sql += pieces[rng() % size_t(pieces.size())];
                sql += seps[rng() % size_t(seps.size())];
            }
            const QString once = formatSql(sql);
            const QString twice = formatSql(once);
            if (tokensOf(once) != tokensOf(sql)) {
                QFAIL(qPrintable(u"tokens changed for: "_s + sql));
            }
            if (twice != once) {
                QFAIL(qPrintable(u"not idempotent for: "_s + sql + u"\n--- once:\n"_s + once
                                 + u"\n--- twice:\n"_s + twice));
            }
        }
    }
};

QTEST_GUILESS_MAIN(TstSqlFormatter)
#include "tst_sql_formatter.moc"
