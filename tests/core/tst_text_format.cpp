#include <quarry/text_format.h>

#include <QJsonDocument>
#include <QTest>

using namespace quarry;

namespace {

TextTable sample()
{
    TextTable t;
    t.columns = { QStringLiteral("id"), QStringLiteral("name") };
    t.kinds = { TextTable::Kind::Number, TextTable::Kind::Text };
    t.rows = { { QStringLiteral("1"), QStringLiteral("a,\"b\"|c") },
               { QStringLiteral("20"), std::nullopt },
               { QStringLiteral("3"), QStringLiteral("") } };
    return t;
}

} // namespace

class TstTextFormat : public QObject
{
    Q_OBJECT

private slots:
    void separatedValues()
    {
        QCOMPARE(formatText(TextFormat::Csv, sample()),
                 QStringLiteral("id,name\n1,\"a,\"\"b\"\"|c\"\n20,\n3,\"\""));
        QCOMPARE(formatText(TextFormat::Tsv, sample(), false),
                 QStringLiteral("1\ta,\"b\"|c\n20\t\n3\t"));
    }

    void markdownEscapesPipesAndBreaks()
    {
        TextTable t = sample();
        t.rows = { { QStringLiteral("1"), QStringLiteral("x|y\nz") } };
        QCOMPARE(formatText(TextFormat::Markdown, t),
                 QStringLiteral("| id | name |\n| --- | --- |\n| 1 | x\\|y<br>z |"));
    }

    void jsonKeepsTypesAndRepeatedNames()
    {
        TextTable t = sample();
        t.columns = { QStringLiteral("id"), QStringLiteral("id") };
        const QString out = formatText(TextFormat::Json, t);
        QVERIFY(QJsonDocument::fromJson(out.toUtf8()).isArray());
        QVERIFY(out.contains(QStringLiteral("{\"id\": 1, \"id_2\": \"a,\\\"b\\\"|c\"}")));
        QVERIFY(out.contains(QStringLiteral("\"id_2\": null")));
    }

    void plainTextAlignsColumns()
    {
        TextTable t = sample();
        t.rows.pop_back();
        QCOMPARE(formatText(TextFormat::PlainText, t),
                 QStringLiteral("id  name\n--  -------\n 1  a,\"b\"|c\n20"));
    }

    void sql()
    {
        TextTable t = sample();
        t.rows
            = { { QStringLiteral("1"), QStringLiteral("O'Hara") }, { std::nullopt, std::nullopt } };
        QCOMPARE(formatText(TextFormat::SqlInsert, t, true, nullptr, QStringLiteral("\"t\"")),
                 QStringLiteral("INSERT INTO \"t\" (\"id\", \"name\") VALUES (1, 'O''Hara');\n"
                                "INSERT INTO \"t\" (\"id\", \"name\") VALUES (NULL, NULL);"));
        QCOMPARE(formatText(TextFormat::SqlInList, t), QStringLiteral("(1)"));
    }
};

QTEST_APPLESS_MAIN(TstTextFormat)
#include "tst_text_format.moc"
