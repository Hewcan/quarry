#include <quarry/ddl_builder.h>

#include <QtTest>

using namespace quarry;

namespace {

class FakeDialect : public ISqlDialect
{
public:
    QString quoteIdentifier(QStringView name) const override
    {
        return QLatin1Char('"') + name.toString().replace(QLatin1Char('"'), QLatin1String("\"\""))
            + QLatin1Char('"');
    }
    QString quoteLiteral(QStringView text) const override { return text.toString(); }
    QString highlightingDefinition() const override { return {}; }
    QStringList keywords() const override { return {}; }
    QStringList builtinFunctions() const override { return {}; }
    std::vector<StatementRange> splitStatements(QStringView) const override { return {}; }
    QString limitClause(qint64, qint64) const override { return {}; }
    QString placeholder(int) const override { return QStringLiteral("?"); }
    QString qualifiedName(const ObjectPath &table) const override
    {
        QStringList quoted;
        for (const QString &part : table.parts.mid(1))
            quoted << quoteIdentifier(part);
        return quoted.join(QLatin1Char('.'));
    }
    std::optional<QString> rowIdentifier() const override { return std::nullopt; }
    TableDdl tableDdl() const override { return ddl; }

    TableDdl ddl { true, true, true, false };
};

TableChange changeOf(const TableDetails &before)
{
    TableChange c;
    c.table = ObjectPath { { QStringLiteral("db"), QStringLiteral("s"), QStringLiteral("t") },
                           ObjectKind::Table };
    c.before = before;
    c.after = before;
    for (const ColumnDef &column : before.columns)
        c.originalColumns << column.name;
    return c;
}

ObjectPath path(const QString &schema, const QString &name)
{
    return ObjectPath { { QStringLiteral("db"), schema, name }, ObjectKind::Table };
}

ObjectPath tablePath()
{
    // Two parts: the fake dialect drops the first (the database), so the name is just "t".
    return ObjectPath { { QStringLiteral("db"), QStringLiteral("t") }, ObjectKind::Table };
}

ColumnDef column(const QString &name, const QString &type, bool nullable = true,
                 const QString &def = {})
{
    ColumnDef c;
    c.name = name;
    c.nativeType = type;
    c.nullable = nullable;
    c.defaultExpression = def;
    return c;
}

QString build(const TableDetails &d, bool isView = false)
{
    return DdlBuilder::build(FakeDialect(), tablePath(), d, isView);
}

QString body(const TableDetails &d)
{
    const QString header = DdlBuilder::header() + QStringLiteral("\n\n");
    const QString text = build(d);
    return text.startsWith(header) ? text.mid(header.size()) : text;
}

TableDetails simple()
{
    TableDetails d;
    d.columns.push_back(column(QStringLiteral("id"), QStringLiteral("integer")));
    d.columns.push_back(column(QStringLiteral("name"), QStringLiteral("text")));
    return d;
}

} // namespace

class TstDdlBuilder : public QObject
{
    Q_OBJECT

private slots:
    void headerIsFirstLine()
    {
        const QString text = build(simple());
        QVERIFY(text.startsWith(DdlBuilder::header() + QStringLiteral("\n\n")));
        QVERIFY(DdlBuilder::header().startsWith(QStringLiteral("-- Reconstructed by Quarry")));
        QVERIFY(!DdlBuilder::header().contains(QLatin1Char('\n')));
    }

    void simplePrimaryKey()
    {
        auto d = simple();
        d.primaryKey = QStringList { QStringLiteral("id") };
        QCOMPARE(body(d),
                 QStringLiteral("CREATE TABLE \"t\" (\n    \"id\" integer,\n    \"name\" text,\n"
                                "    PRIMARY KEY (\"id\")\n);\n"));
    }

    void compositePrimaryKey()
    {
        auto d = simple();
        d.primaryKey = QStringList { QStringLiteral("id"), QStringLiteral("name") };
        QVERIFY(body(d).contains(QStringLiteral("    PRIMARY KEY (\"id\", \"name\")\n);")));
    }

    void noPrimaryKey()
    {
        QCOMPARE(
            body(simple()),
            QStringLiteral("CREATE TABLE \"t\" (\n    \"id\" integer,\n    \"name\" text\n);\n"));
    }

    void notNullAndDefault()
    {
        TableDetails d;
        d.columns.push_back(column(QStringLiteral("a"), QStringLiteral("int"), false));
        d.columns.push_back(
            column(QStringLiteral("b"), QStringLiteral("text"), true, QStringLiteral("'x'::text")));
        d.columns.push_back(column(QStringLiteral("c"), QStringLiteral("int"), false,
                                   QStringLiteral("nextval('s')")));
        QCOMPARE(body(d),
                 QStringLiteral("CREATE TABLE \"t\" (\n    \"a\" int NOT NULL,\n"
                                "    \"b\" text DEFAULT 'x'::text,\n"
                                "    \"c\" int NOT NULL DEFAULT nextval('s')\n);\n"));
    }

    void foreignKeyWithoutName()
    {
        auto d = simple();
        d.foreignKeys.push_back(ForeignKeyDef { {},
                                                { QStringLiteral("id") },
                                                path(QStringLiteral("public"), QStringLiteral("o")),
                                                { QStringLiteral("oid") } });
        QVERIFY(body(d).contains(QStringLiteral("    \"name\" text,\n    FOREIGN KEY (\"id\") "
                                                "REFERENCES \"public\".\"o\" (\"oid\")\n);")));
        QVERIFY(!body(d).contains(QStringLiteral("CONSTRAINT")));
    }

    void foreignKeyWithName()
    {
        auto d = simple();
        d.foreignKeys.push_back(ForeignKeyDef { QStringLiteral("fk_o"),
                                                { QStringLiteral("id") },
                                                path(QStringLiteral("public"), QStringLiteral("o")),
                                                { QStringLiteral("oid") } });
        QVERIFY(body(d).contains(QStringLiteral("    CONSTRAINT \"fk_o\" FOREIGN KEY (\"id\") "
                                                "REFERENCES \"public\".\"o\" (\"oid\")")));
    }

    void compositeForeignKeyOtherSchema()
    {
        auto d = simple();
        d.foreignKeys.push_back(ForeignKeyDef { QStringLiteral("fk"),
                                                { QStringLiteral("id"), QStringLiteral("name") },
                                                path(QStringLiteral("other"), QStringLiteral("p")),
                                                { QStringLiteral("a"), QStringLiteral("b") } });
        QVERIFY(body(d).contains(
            QStringLiteral("CONSTRAINT \"fk\" FOREIGN KEY (\"id\", \"name\") REFERENCES "
                           "\"other\".\"p\" (\"a\", \"b\")")));
    }

    void plainIndex()
    {
        auto d = simple();
        d.indexes.push_back(IndexDef { QStringLiteral("ix"), { QStringLiteral("name") }, false });
        QVERIFY(
            body(d).endsWith(QStringLiteral(");\n\nCREATE INDEX \"ix\" ON \"t\" (\"name\");\n")));
    }

    void uniqueIndex()
    {
        auto d = simple();
        d.indexes.push_back(IndexDef {
            QStringLiteral("ux"), { QStringLiteral("name"), QStringLiteral("id") }, true });
        QVERIFY(body(d).endsWith(
            QStringLiteral("\n\nCREATE UNIQUE INDEX \"ux\" ON \"t\" (\"name\", \"id\");\n")));
    }

    void primaryKeyIndexNotRepeated()
    {
        auto d = simple();
        d.primaryKey = QStringList { QStringLiteral("id"), QStringLiteral("name") };
        d.indexes.push_back(IndexDef {
            QStringLiteral("pk"), { QStringLiteral("id"), QStringLiteral("name") }, true });
        // same columns in another order, and the same columns but not unique, are real indexes
        d.indexes.push_back(IndexDef {
            QStringLiteral("rev"), { QStringLiteral("name"), QStringLiteral("id") }, true });
        d.indexes.push_back(IndexDef {
            QStringLiteral("nu"), { QStringLiteral("id"), QStringLiteral("name") }, false });
        const QString text = body(d);
        QVERIFY(!text.contains(QStringLiteral("\"pk\"")));
        QVERIFY(text.contains(QStringLiteral("CREATE UNIQUE INDEX \"rev\"")));
        QVERIFY(text.contains(QStringLiteral("CREATE INDEX \"nu\"")));
    }

    void quotesAreEscaped()
    {
        TableDetails d;
        d.columns.push_back(column(QStringLiteral("we\"ird"), QStringLiteral("int")));
        d.primaryKey = QStringList { QStringLiteral("we\"ird") };
        d.indexes.push_back(
            IndexDef { QStringLiteral("i\"x"), { QStringLiteral("we\"ird") }, false });
        const QString text = DdlBuilder::build(
            FakeDialect(),
            ObjectPath { { QStringLiteral("db"), QStringLiteral("ta\"ble") }, ObjectKind::Table },
            d);
        QVERIFY(text.contains(QStringLiteral("CREATE TABLE \"ta\"\"ble\" (")));
        QVERIFY(text.contains(QStringLiteral("    \"we\"\"ird\" int,")));
        QVERIFY(text.contains(QStringLiteral("PRIMARY KEY (\"we\"\"ird\")")));
        QVERIFY(text.contains(
            QStringLiteral("CREATE INDEX \"i\"\"x\" ON \"ta\"\"ble\" (\"we\"\"ird\");")));
    }

    void noColumns()
    {
        QCOMPARE(build({}),
                 DdlBuilder::header()
                     + QStringLiteral("\n\n-- No columns are known for this table.\n"));
    }

    void view()
    {
        auto d = simple();
        d.columns.push_back(column(QStringLiteral("n"), {}));
        d.columns.back().type = ValueType::Int64;
        d.primaryKey = QStringList { QStringLiteral("id") };
        QCOMPARE(build(d, true),
                 DdlBuilder::header()
                     + QStringLiteral("\n\n-- The definition of a view is not available here.\n"
                                      "--   id integer\n--   name text\n--   n INT64\n"));
    }

    void emptyNativeTypeUsesValueTypeName()
    {
        TableDetails d;
        d.columns.push_back(column(QStringLiteral("a"), {}));
        d.columns.back().type = ValueType::DateTimeTz;
        d.columns.push_back(column(QStringLiteral("b"), {}));
        d.columns.back().type = ValueType::Uuid;
        d.columns.push_back(column(QStringLiteral("c"), {}));
        QCOMPARE(body(d),
                 QStringLiteral("CREATE TABLE \"t\" (\n    \"a\" DATETIMETZ,\n    \"b\" UUID,\n"
                                "    \"c\" OTHER\n);\n"));
    }

    void deterministic()
    {
        auto d = simple();
        d.primaryKey = QStringList { QStringLiteral("id") };
        d.indexes.push_back(IndexDef { QStringLiteral("ix"), { QStringLiteral("name") }, false });
        QCOMPARE(build(d), build(d));
    }

    void fullOutput()
    {
        TableDetails d;
        d.columns.push_back(column(QStringLiteral("id"), QStringLiteral("integer"), false));
        d.columns.push_back(column(QStringLiteral("email"), QStringLiteral("varchar(80)"), false));
        d.columns.push_back(column(QStringLiteral("org_id"), QStringLiteral("integer")));
        d.columns.push_back(column(QStringLiteral("active"), QStringLiteral("boolean"), false,
                                   QStringLiteral("true")));
        d.primaryKey = QStringList { QStringLiteral("id") };
        d.foreignKeys.push_back(ForeignKeyDef { QStringLiteral("fk_org"),
                                                { QStringLiteral("org_id") },
                                                path(QStringLiteral("hr"), QStringLiteral("orgs")),
                                                { QStringLiteral("id") } });
        d.indexes.push_back(IndexDef { QStringLiteral("t_pkey"), { QStringLiteral("id") }, true });
        d.indexes.push_back(
            IndexDef { QStringLiteral("t_email_key"), { QStringLiteral("email") }, true });
        d.indexes.push_back(
            IndexDef { QStringLiteral("t_org_idx"), { QStringLiteral("org_id") }, false });
        const QString expected = QStringLiteral(
            "-- Reconstructed by Quarry from the table's structure. CHECK constraints, triggers "
            "and engine options are not included.\n"
            "\n"
            "CREATE TABLE \"t\" (\n"
            "    \"id\" integer NOT NULL,\n"
            "    \"email\" varchar(80) NOT NULL,\n"
            "    \"org_id\" integer,\n"
            "    \"active\" boolean NOT NULL DEFAULT true,\n"
            "    PRIMARY KEY (\"id\"),\n"
            "    CONSTRAINT \"fk_org\" FOREIGN KEY (\"org_id\") REFERENCES \"hr\".\"orgs\" "
            "(\"id\")\n"
            ");\n"
            "\n"
            "CREATE UNIQUE INDEX \"t_email_key\" ON \"t\" (\"email\");\n"
            "\n"
            "CREATE INDEX \"t_org_idx\" ON \"t\" (\"org_id\");\n");
        QCOMPARE(build(d), expected);
    }

    // ---- the table editor (H31) ----

    void alterRunsInAnOrderThatWorks()
    {
        TableDetails d;
        d.columns
            = { column(QStringLiteral("id"), QStringLiteral("integer"), false),
                column(QStringLiteral("a"), QStringLiteral("text"), true, QStringLiteral("'1'")),
                column(QStringLiteral("gone"), QStringLiteral("text")) };
        d.primaryKey = QStringList { QStringLiteral("id") };
        d.primaryKeyName = QStringLiteral("t_pkey");
        d.indexes = { { QStringLiteral("ix"), { QStringLiteral("gone") }, false },
                      { QStringLiteral("uq"), { QStringLiteral("a") }, true, true } };
        d.foreignKeys = { { QStringLiteral("fk"),
                            { QStringLiteral("gone") },
                            path(QStringLiteral("s"), QStringLiteral("o")),
                            { QStringLiteral("id") } } };
        TableChange c = changeOf(d);
        c.newName = QStringLiteral("t2");
        c.after.columns.pop_back();
        c.originalColumns.removeLast();
        c.after.columns[1].name = QStringLiteral("b");
        c.after.columns[1].nativeType = QStringLiteral("integer");
        c.after.columns[1].defaultExpression = QStringLiteral("1");
        c.after.columns[1].nullable = false;
        c.after.columns.push_back(column(QStringLiteral("n"), QStringLiteral("integer")));
        c.originalColumns << QString();
        c.after.primaryKey = QStringList { QStringLiteral("id"), QStringLiteral("b") };
        c.after.indexes = { { QStringLiteral("ix2"), { QStringLiteral("n") }, true } };
        c.after.foreignKeys = {
            { {}, { QStringLiteral("n") }, path(QStringLiteral("s"), QStringLiteral("o")), {} }
        };
        const auto out = DdlBuilder::alterStatements(FakeDialect(), c);
        QVERIFY(out);
        const QString alter = QStringLiteral("ALTER TABLE \"s\".\"t\" ");
        const QStringList expected {
            alter + QStringLiteral("DROP CONSTRAINT \"fk\""),
            QStringLiteral("DROP INDEX \"s\".\"ix\""),
            alter + QStringLiteral("DROP CONSTRAINT \"uq\""),
            alter + QStringLiteral("DROP CONSTRAINT \"t_pkey\""),
            alter + QStringLiteral("DROP COLUMN \"gone\""),
            alter + QStringLiteral("RENAME COLUMN \"a\" TO \"b\""),
            alter + QStringLiteral("ALTER COLUMN \"b\" DROP DEFAULT"),
            alter + QStringLiteral("ALTER COLUMN \"b\" TYPE integer"),
            alter + QStringLiteral("ALTER COLUMN \"b\" SET DEFAULT 1"),
            alter + QStringLiteral("ALTER COLUMN \"b\" SET NOT NULL"),
            alter + QStringLiteral("ADD COLUMN \"n\" integer"),
            alter + QStringLiteral("ADD CONSTRAINT \"t_pkey\" PRIMARY KEY (\"id\", \"b\")"),
            QStringLiteral("CREATE UNIQUE INDEX \"ix2\" ON \"s\".\"t\" (\"n\")"),
            alter + QStringLiteral("ADD FOREIGN KEY (\"n\") REFERENCES \"s\".\"o\""),
            alter + QStringLiteral("RENAME TO \"t2\""),
        };
        QCOMPARE(out.value(), expected);
    }

    void aRenamedKeyColumnIsNotAKeyChange()
    {
        auto d = simple();
        d.primaryKey = QStringList { QStringLiteral("name"), QStringLiteral("id") };
        TableChange c = changeOf(d);
        c.after.columns[0].name = QStringLiteral("key");
        c.after.primaryKey = QStringList { QStringLiteral("name"), QStringLiteral("key") };
        const auto out = DdlBuilder::alterStatements(FakeDialect(), c);
        QVERIFY(out);
        QCOMPARE(out.value(),
                 QStringList {
                     QStringLiteral("ALTER TABLE \"s\".\"t\" RENAME COLUMN \"id\" TO \"key\"") });
    }

    // Dropping a column takes its index and foreign key with it: the ones asked for with the same
    // names on a new column of that name have to be created again.
    void whatUsedADroppedColumnIsCreatedAgain()
    {
        auto d = simple();
        d.indexes = { { QStringLiteral("ix"), { QStringLiteral("name") }, true } };
        d.foreignKeys = { { QStringLiteral("fk"),
                            { QStringLiteral("name") },
                            path(QStringLiteral("s"), QStringLiteral("o")),
                            { QStringLiteral("id") } } };
        TableChange c = changeOf(d);
        c.originalColumns[1] = QString(); // dropped, and a new one called the same
        const auto out = DdlBuilder::alterStatements(FakeDialect(), c);
        QVERIFY(out);
        const QString alter = QStringLiteral("ALTER TABLE \"s\".\"t\" ");
        QCOMPARE(out.value(),
                 (QStringList {
                     alter + QStringLiteral("DROP CONSTRAINT \"fk\""),
                     QStringLiteral("DROP INDEX \"s\".\"ix\""),
                     alter + QStringLiteral("DROP COLUMN \"name\""),
                     alter + QStringLiteral("ADD COLUMN \"name\" text"),
                     QStringLiteral("CREATE UNIQUE INDEX \"ix\" ON \"s\".\"t\" (\"name\")"),
                     alter
                         + QStringLiteral("ADD CONSTRAINT \"fk\" FOREIGN KEY (\"name\") REFERENCES "
                                          "\"s\".\"o\" (\"id\")"),
                 }));
    }

    // The index follows a renamed column; asking for one on a new column with the old name is
    // another index.
    void anIndexFollowsItsRenamedColumn()
    {
        auto d = simple();
        d.indexes = { { QStringLiteral("ix"), { QStringLiteral("name") }, false } };
        TableChange c = changeOf(d);
        c.after.columns[1].name = QStringLiteral("label");
        c.after.indexes[0].columns = { QStringLiteral("label") };
        const QString rename
            = QStringLiteral("ALTER TABLE \"s\".\"t\" RENAME COLUMN \"name\" TO \"label\"");
        auto out = DdlBuilder::alterStatements(FakeDialect(), c);
        QVERIFY(out);
        QCOMPARE(out.value(), QStringList { rename });

        c.after.columns.push_back(column(QStringLiteral("name"), QStringLiteral("text")));
        c.originalColumns << QString();
        c.after.indexes[0].columns = { QStringLiteral("name") };
        out = DdlBuilder::alterStatements(FakeDialect(), c);
        QVERIFY(out);
        QCOMPARE(out.value().size(), 4);
        QCOMPARE(out.value().first(), QStringLiteral("DROP INDEX \"s\".\"ix\""));
        QVERIFY(out.value().last().startsWith(QStringLiteral("CREATE INDEX \"ix\"")));
    }

    void renamesWaitForTheNameToBeFree()
    {
        TableChange c = changeOf(simple());
        c.after.columns[0].name = QStringLiteral("name");
        c.after.columns[1].name = QStringLiteral("label");
        const auto out = DdlBuilder::alterStatements(FakeDialect(), c);
        QVERIFY(out);
        QCOMPARE(out.value(),
                 (QStringList {
                     QStringLiteral("ALTER TABLE \"s\".\"t\" RENAME COLUMN \"name\" TO \"label\""),
                     QStringLiteral("ALTER TABLE \"s\".\"t\" RENAME COLUMN \"id\" TO \"name\"") }));

        c.after.columns[1].name = QStringLiteral("id"); // a swap
        const auto swapped = DdlBuilder::alterStatements(FakeDialect(), c);
        QVERIFY(!swapped);
        QCOMPARE(swapped.error().kind, ErrorKind::Unsupported);
    }

    void whatTheEngineCannotChangeIsRefused()
    {
        FakeDialect limited;
        limited.ddl = { true, false, false, true };
        auto d = simple();
        d.indexes = { { QStringLiteral("uq"), { QStringLiteral("name") }, true, true } };
        const auto refused = [&](auto edit) {
            TableChange c = changeOf(d);
            edit(c.after);
            const auto out = DdlBuilder::alterStatements(limited, c);
            return !out && out.error().kind == ErrorKind::Unsupported;
        };
        QVERIFY(refused([](TableDetails &t) { t.columns[0].nativeType = QStringLiteral("text"); }));
        QVERIFY(refused([](TableDetails &t) { t.columns[0].nullable = false; }));
        QVERIFY(
            refused([](TableDetails &t) { t.columns[0].defaultExpression = QStringLiteral("1"); }));
        QVERIFY(refused([](TableDetails &t) { t.primaryKey = QStringList { t.columns[0].name }; }));
        QVERIFY(refused([](TableDetails &t) { t.indexes.clear(); }));
        QVERIFY(refused([](TableDetails &t) {
            t.foreignKeys = {
                { {}, { QStringLiteral("id") }, path(QStringLiteral("s"), QStringLiteral("o")), {} }
            };
        }));
    }

    // SQLite: the index carries the database, the table and the target of a key do not.
    void localNames()
    {
        FakeDialect local;
        local.ddl.localNames = true;
        auto d = simple();
        d.indexes = { { QStringLiteral("ix"), { QStringLiteral("name") }, false } };
        d.foreignKeys = { { {},
                            { QStringLiteral("id") },
                            path(QStringLiteral("s"), QStringLiteral("o")),
                            { QStringLiteral("id") } } };
        const QStringList out = DdlBuilder::createStatements(
            local, path(QStringLiteral("s"), QStringLiteral("t")), d);
        QCOMPARE(out.size(), 2);
        QVERIFY(out.at(0).startsWith(QStringLiteral("CREATE TABLE \"s\".\"t\" (\n")));
        QVERIFY(out.at(0).contains(QStringLiteral("REFERENCES \"o\" (\"id\")")));
        QCOMPARE(out.at(1), QStringLiteral("CREATE INDEX \"s\".\"ix\" ON \"t\" (\"name\")"));
    }
};

QTEST_GUILESS_MAIN(TstDdlBuilder)
#include "tst_ddl_builder.moc"
