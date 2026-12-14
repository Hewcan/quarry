#include <quarry/text_search.h>

#include <QElapsedTimer>
#include <QtTest>

using namespace quarry;
using namespace Qt::StringLiterals;

class TstTextSearch : public QObject
{
    Q_OBJECT

private slots:
    void plainCaseInsensitiveByDefault()
    {
        const SearchResult r = searchText(u"Select select SELECT"_s, u"select"_s, {});
        QCOMPARE(r.matches.size(), size_t(3));
        QCOMPARE(r.matches[1].start, qsizetype(7));
    }

    void matchCase()
    {
        SearchOptions o;
        o.matchCase = true;
        QCOMPARE(searchText(u"Select select SELECT"_s, u"select"_s, o).matches.size(), size_t(1));
    }

    void wholeWord()
    {
        SearchOptions o;
        o.wholeWord = true;
        const SearchResult r = searchText(u"id idx _id id, (id) id_1 id"_s, u"id"_s, o);
        QCOMPARE(r.matches.size(), size_t(4));
    }

    void regex()
    {
        SearchOptions o;
        o.regex = true;
        const SearchResult r = searchText(u"a1 b22 c333"_s, u"[a-c]\\d+"_s, o);
        QCOMPARE(r.matches.size(), size_t(3));
        QCOMPARE(r.matches[2].length, qsizetype(4));
    }

    void regexWholeWord()
    {
        SearchOptions o;
        o.regex = true;
        o.wholeWord = true;
        QCOMPARE(searchText(u"cat concat cat."_s, u"cat"_s, o).matches.size(), size_t(2));
    }

    void invalidRegexReportsAnError()
    {
        SearchOptions o;
        o.regex = true;
        const SearchResult r = searchText(u"abc"_s, u"(["_s, o);
        QVERIFY(!r.error.isEmpty());
        QVERIFY(r.matches.empty());
    }

    void emptyNeedleAndZeroLengthMatches()
    {
        SearchOptions o;
        o.regex = true;
        QVERIFY(searchText(u"abc"_s, u""_s, o).matches.empty());
        QVERIFY(searchText(u"abc"_s, u"x*"_s, o).matches.empty());
    }

    void limitTruncates()
    {
        const SearchResult r = searchText(u"aaaa"_s, u"a"_s, {}, 2);
        QCOMPARE(r.matches.size(), size_t(2));
        QVERIFY(r.truncated);
    }

    void replaceAllPlain()
    {
        const ReplaceResult r = replaceAllText(u"a b a"_s, u"a"_s, u"xx"_s, {});
        QCOMPARE(r.text, u"xx b xx"_s);
        QCOMPARE(r.count, qsizetype(2));
    }

    void replaceAllRegexGroups()
    {
        SearchOptions o;
        o.regex = true;
        const ReplaceResult r = replaceAllText(u"k=1, m=2"_s, u"(\\w)=(\\d)"_s, u"$2=$1 $$"_s, o);
        QCOMPARE(r.text, u"1=k $, 2=m $"_s);
        QCOMPARE(r.count, qsizetype(2));
    }

    void replaceAllBadRegexLeavesText()
    {
        SearchOptions o;
        o.regex = true;
        const ReplaceResult r = replaceAllText(u"abc"_s, u"("_s, u"x"_s, o);
        QVERIFY(!r.error.isEmpty());
        QCOMPARE(r.text, u"abc"_s);
        QCOMPARE(r.count, qsizetype(0));
    }

    void replacementForOneMatch()
    {
        SearchOptions o;
        o.regex = true;
        const QString text = u"ab12 cd34"_s;
        const SearchResult r = searchText(text, u"([a-z]+)(\\d+)"_s, o);
        QCOMPARE(replacementFor(text, r.matches[1], u"([a-z]+)(\\d+)"_s, u"$2$1"_s, o),
                 u"34cd"_s);
    }

    // Budget: a keystroke of search over 10 000 lines <= 16 ms (PERFORMANCE.md).
    void tenThousandLinesWithinBudget()
    {
        QString text;
        for (int i = 0; i < 10000; ++i) {
            text += u"SELECT id, name FROM customers WHERE id = "_s + QString::number(i)
                + u" AND status = 'active';\n"_s;
        }
        SearchOptions o;
        o.wholeWord = true;
        QElapsedTimer timer;
        qint64 best = std::numeric_limits<qint64>::max();
        qsizetype count = 0;
        for (int rep = 0; rep < 5; ++rep) {
            timer.start();
            count = qsizetype(searchText(text, u"customers"_s, o).matches.size());
            best = std::min(best, timer.nsecsElapsed());
        }
        QCOMPARE(count, qsizetype(10000));
        qInfo() << "search over 10 000 lines (best of 5):" << best / 1e6 << "ms";
        // The 16 ms budget is a release-build figure; the debug build (no inlining, checked
        // iterators) gets 10x.
#ifdef NDEBUG
        constexpr qint64 kBudgetNs = 16'000'000;
#else
        constexpr qint64 kBudgetNs = 160'000'000;
#endif
        QVERIFY2(best < kBudgetNs, "plain search exceeds the budget");

        o.regex = true;
        best = std::numeric_limits<qint64>::max();
        for (int rep = 0; rep < 5; ++rep) {
            timer.start();
            count = qsizetype(searchText(text, u"id = \\d+"_s, o).matches.size());
            best = std::min(best, timer.nsecsElapsed());
        }
        QCOMPARE(count, qsizetype(10000));
        qInfo() << "regex over 10 000 lines (best of 5):" << best / 1e6 << "ms";
    }
};

QTEST_GUILESS_MAIN(TstTextSearch)
#include "tst_text_search.moc"
