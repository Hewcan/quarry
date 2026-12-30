#include "ui/connection_form_model.h"
#include "ui/connection_url.h"

#include <QAbstractItemModelTester>
#include <QSignalSpy>
#include <QtTest>

using namespace quarry;
using namespace quarry::ui;

namespace {

using Kind = ConnectionField::Kind;

ConnectionField makeField(const QString &key, Kind kind = Kind::Text, const QVariant &value = {})
{
    ConnectionField f;
    f.key = key;
    f.label = key;
    f.kind = kind;
    f.defaultValue = value;
    return f;
}

// Rows: 0 server, 1 port, 2 database, 3 user, 4 sslmode, 5 trust.
std::vector<ConnectionField> serverFields(const QString &serverKey = QStringLiteral("host"))
{
    ConnectionField ssl = makeField(QStringLiteral("sslmode"), Kind::Enum);
    ssl.enumValues = { QStringLiteral("prefer"), QStringLiteral("require") };
    return { makeField(serverKey, Kind::Text, QStringLiteral("localhost")),
             makeField(QStringLiteral("port"), Kind::Number, 3306),
             makeField(QStringLiteral("database")),
             makeField(QStringLiteral("user")),
             ssl,
             makeField(QStringLiteral("trust"), Kind::Bool, false),
             makeField(QStringLiteral("password"), Kind::Secret) };
}

void fill(ConnectionFormModel &form)
{
    form.setFields(serverFields(), false, QStringLiteral("mysql"));
}

QString value(const ConnectionFormModel &form, int row)
{
    return form.data(form.index(row), ConnectionFormModel::ValueRole).toString();
}

bool readOnly(const ConnectionFormModel &form, int row)
{
    return form.data(form.index(row), ConnectionFormModel::ReadOnlyRole).toBool();
}

} // namespace

class TstConnectionUrl : public QObject
{
    Q_OBJECT

private slots:
    void urlAndPartsRoundTrip_data();
    void urlAndPartsRoundTrip();
    void readsWhatPeoplePaste();
    void invalidUrls_data();
    void invalidUrls();

    void onlyEnginesWithAServerAndAPortHaveIt();
    void byHostTheUrlIsAPreview();
    void byUrlTheAddressComesFromTheUrl();
    void aPastedPasswordLeavesTheUrl();
    void aTypedPasswordLeavesTheUrlWhenCommitted();
    void parametersGoToTheirFieldOrAreKept();
    void anInvalidUrlBlocksAndSwitchingLosesNothing();
    void theModeIsSavedWithTheConnection();
};

void TstConnectionUrl::urlAndPartsRoundTrip_data()
{
    QTest::addColumn<QString>("engine");
    QTest::addColumn<QString>("server");
    QTest::addColumn<QString>("port");
    QTest::addColumn<QString>("database");
    QTest::addColumn<QString>("url");

    const QString my = QStringLiteral("mysql");
    const QString pg = QStringLiteral("postgres");
    QTest::newRow("mysql") << my << "host" << "3306" << "base" << "mysql://host:3306/base";
    QTest::newRow("postgres") << pg << "db.example.com" << "5432" << "shop"
                              << "postgresql://db.example.com:5432/shop";
    QTest::newRow("instance") << QStringLiteral("mssql") << "win\\SQLEXPRESS" << "1433" << "crm"
                              << "sqlserver://win%5CSQLEXPRESS:1433/crm";
    QTest::newRow("other engine") << QStringLiteral("acme") << "h" << "1" << "d" << "acme://h:1/d";
    QTest::newRow("no database") << my << "host" << "3306" << "" << "mysql://host:3306";
    QTest::newRow("no port") << my << "host" << "" << "base" << "mysql://host/base";
    QTest::newRow("ipv6") << pg << "::1" << "5432" << "shop" << "postgresql://[::1]:5432/shop";
    QTest::newRow("ipv6 bare") << pg << "2001:db8::7" << "" << "" << "postgresql://[2001:db8::7]";
    QTest::newRow("ipv6 zone") << pg << "fe80::1%eth0" << "5432" << ""
                               << "postgresql://[fe80::1%25eth0]:5432";
    QTest::newRow("encoded") << my << "host" << "3306" << QStringLiteral("a/b ?#@%é")
                             << "mysql://host:3306/a%2Fb%20%3F%23%40%25%C3%A9";
    QTest::newRow("socket") << pg << "/var/run/postgresql" << "5432" << "d"
                            << "postgresql://%2Fvar%2Frun%2Fpostgresql:5432/d";
    QTest::newRow("underscore") << my << "my_db" << "3306" << "d" << "mysql://my_db:3306/d";
}

void TstConnectionUrl::urlAndPartsRoundTrip()
{
    QFETCH(const QString, engine);
    QFETCH(const QString, server);
    QFETCH(const QString, port);
    QFETCH(const QString, database);
    QFETCH(const QString, url);

    QCOMPARE(ConnectionUrl::format(ConnectionUrl::schemeFor(engine), server, port, database, {}),
             url);
    const ConnectionUrl parts = ConnectionUrl::parse(url, engine);
    QCOMPARE(parts.error, QString());
    QCOMPARE(parts.server, server);
    QCOMPARE(parts.port, port);
    QCOMPARE(parts.database, database);
}

void TstConnectionUrl::readsWhatPeoplePaste()
{
    const ConnectionUrl a = ConnectionUrl::parse(
        QStringLiteral("  MariaDB://ana%40corp:p%40ss%3Aw%2F1@db:3307/shop?useSSL=a%26b&x  "),
        QStringLiteral("mysql"));
    QCOMPARE(a.error, QString());
    QCOMPARE(a.scheme, QStringLiteral("mariadb"));
    QCOMPARE(a.user, QStringLiteral("ana@corp"));
    QCOMPARE(a.password, QStringLiteral("p@ss:w/1"));
    QCOMPARE(a.server, QStringLiteral("db"));
    QCOMPARE(a.port, QStringLiteral("3307"));
    QCOMPARE(a.database, QStringLiteral("shop"));
    QCOMPARE(a.params.size(), size_t(2));
    QCOMPARE(a.params[0].name, QStringLiteral("useSSL"));
    QCOMPARE(a.params[0].value, QStringLiteral("a&b"));
    QCOMPARE(a.params[0].raw, QStringLiteral("useSSL=a%26b"));
    QCOMPARE(a.params[1].name, QStringLiteral("x"));

    // An `@` of the password that was not encoded: the last one ends it.
    const ConnectionUrl b = ConnectionUrl::parse(QStringLiteral("postgres://u:p@ss@[::1]"),
                                                 QStringLiteral("postgres"));
    QCOMPARE(b.error, QString());
    QCOMPARE(b.password, QStringLiteral("p@ss"));
    QCOMPARE(b.server, QStringLiteral("::1"));

    // The password as a parameter is a password too, not something to keep.
    const ConnectionUrl c = ConnectionUrl::parse(
        QStringLiteral("postgresql://h/d?user=u&Password=s3cret"), QStringLiteral("postgres"));
    QCOMPARE(c.password, QStringLiteral("s3cret"));
    QCOMPARE(c.params.size(), size_t(1));
}

void TstConnectionUrl::invalidUrls_data()
{
    QTest::addColumn<QString>("url");
    QTest::newRow("empty") << "  ";
    QTest::newRow("no scheme") << "host:3306/base";
    QTest::newRow("other engine") << "postgresql://host/base";
    QTest::newRow("jdbc") << "jdbc:mysql://host/base";
    QTest::newRow("no server") << "mysql://";
    QTest::newRow("no server, port") << "mysql://:3306/base";
    QTest::newRow("no server, user") << "mysql://user:p@";
    QTest::newRow("port text") << "mysql://host:abc/base";
    QTest::newRow("port empty") << "mysql://host:/base";
    QTest::newRow("port zero") << "mysql://host:0/base";
    QTest::newRow("port high") << "mysql://host:65536/base";
    QTest::newRow("ipv6 without brackets") << "mysql://::1/base";
    QTest::newRow("ipv6 not closed") << "mysql://[::1/base";
    QTest::newRow("not ipv6") << "mysql://[host]/base";
    QTest::newRow("after the bracket") << "mysql://[::1]3306/base";
    QTest::newRow("bad percent") << "mysql://host/100%";
    // Without these two, a part of the password would be taken for the database or a parameter.
    QTest::newRow("slash in the password") << "mysql://user:12/34@host/base";
    QTest::newRow("question mark in the password") << "mysql://user:12?34@host/base";
    // It would be stored in plain text.
    QTest::newRow("other secret") << "mysql://host/base?sslpassword=x";
}

void TstConnectionUrl::invalidUrls()
{
    QFETCH(const QString, url);
    QVERIFY(!ConnectionUrl::parse(url, QStringLiteral("mysql")).error.isEmpty());
}

void TstConnectionUrl::onlyEnginesWithAServerAndAPortHaveIt()
{
    ConnectionFormModel form;
    fill(form);
    QVERIFY(form.urlAvailable());
    form.setFields(serverFields(QStringLiteral("server")), false, QStringLiteral("mssql"));
    QVERIFY(form.urlAvailable());
    QCOMPARE(form.url(), QStringLiteral("sqlserver://localhost:3306"));

    // SQLite, ODBC
    form.setFields({ makeField(QStringLiteral("file")) }, false, QStringLiteral("sqlite"));
    QVERIFY(!form.urlAvailable());
    QCOMPARE(form.url(), QString());
    form.setByUrl(true);
    QVERIFY(!form.byUrl());
    form.setValues({ { QLatin1String(kConnectByKey), QStringLiteral("url") } });
    QVERIFY(!form.byUrl());
    QVERIFY(form.isValid());
}

void TstConnectionUrl::byHostTheUrlIsAPreview()
{
    ConnectionFormModel form;
    fill(form);
    QVERIFY(!form.byUrl());
    QSignalSpy changed(&form, &ConnectionFormModel::urlChanged);
    form.setValue(0, QStringLiteral("::1"));
    form.setValue(1, QStringLiteral("3307"));
    form.setValue(2, QStringLiteral("my shop"));
    QCOMPARE(changed.count(), 3);
    QCOMPARE(form.url(), QStringLiteral("mysql://[::1]:3307/my%20shop"));
    form.setValue(3, QStringLiteral("ana"));
    QCOMPARE(form.url(), QStringLiteral("mysql://[::1]:3307/my%20shop"));
    QVERIFY(!readOnly(form, 0));

    form.setUrl(QStringLiteral("mysql://other/base")); // read-only
    QCOMPARE(value(form, 0), QStringLiteral("::1"));
}

void TstConnectionUrl::byUrlTheAddressComesFromTheUrl()
{
    ConnectionFormModel form;
    QAbstractItemModelTester tester(&form, QAbstractItemModelTester::FailureReportingMode::QtTest);
    fill(form);
    form.setValue(2, QStringLiteral("shop"));
    form.setByUrl(true);
    QVERIFY(form.isDirty());
    QCOMPARE(form.url(), QStringLiteral("mysql://localhost:3306/shop"));
    for (int row = 0; row < form.rowCount(); ++row)
        QCOMPARE(readOnly(form, row), row < 3);

    form.setUrl(QStringLiteral("mariadb://[2001:db8::7]:3310/a%2Fb"));
    QCOMPARE(value(form, 0), QStringLiteral("2001:db8::7"));
    QCOMPARE(value(form, 1), QStringLiteral("3310"));
    QCOMPARE(value(form, 2), QStringLiteral("a/b"));
    QCOMPARE(form.url(), QStringLiteral("mariadb://[2001:db8::7]:3310/a%2Fb")); // as written

    // What the URL leaves out goes back to the engine's default, not to the value before.
    form.setUrl(QStringLiteral("mysql://db"));
    QCOMPARE(value(form, 1), QStringLiteral("3306"));
    QCOMPARE(value(form, 2), QString());

    form.setValue(0, QStringLiteral("ignored"));
    QCOMPARE(value(form, 0), QStringLiteral("db"));
    form.setValue(3, QStringLiteral("ana")); // the other fields are still edited
    QCOMPARE(value(form, 3), QStringLiteral("ana"));
}

void TstConnectionUrl::aPastedPasswordLeavesTheUrl()
{
    ConnectionFormModel form;
    fill(form);
    form.setByUrl(true);
    QSignalSpy password(&form, &ConnectionFormModel::urlPasswordFound);
    form.setUrl(QStringLiteral("mysql://ana:s%40cret@db:3307/shop"));
    QCOMPARE(password.count(), 1);
    QCOMPARE(password.at(0).at(0).toString(), QStringLiteral("s@cret"));
    QCOMPARE(form.url(), QStringLiteral("mysql://db:3307/shop"));
    QCOMPARE(value(form, 3), QStringLiteral("ana"));
    const QVariantMap values = form.values();
    for (const QVariant &v : values)
        QVERIFY(!v.toString().contains(QLatin1String("cret")));
}

void TstConnectionUrl::aTypedPasswordLeavesTheUrlWhenCommitted()
{
    ConnectionFormModel form;
    fill(form);
    form.setByUrl(true);
    QSignalSpy password(&form, &ConnectionFormModel::urlPasswordFound);
    const QString typed = QStringLiteral("mysql://ana:p@ss@db/shop");
    form.setUrl({});
    for (qsizetype i = 1; i <= typed.size(); ++i)
        form.setUrl(typed.left(i));
    QCOMPARE(password.count(), 0); // "p" was not the password
    QCOMPARE(form.url(), typed);
    QCOMPARE(value(form, 0), QStringLiteral("db"));
    form.commitUrl();
    QCOMPARE(password.count(), 1);
    QCOMPARE(password.at(0).at(0).toString(), QStringLiteral("p@ss"));
    QCOMPARE(form.url(), QStringLiteral("mysql://db:3306/shop"));
    form.commitUrl();
    QCOMPARE(password.count(), 1);
}

void TstConnectionUrl::parametersGoToTheirFieldOrAreKept()
{
    ConnectionFormModel form;
    fill(form);
    form.setByUrl(true);
    form.setUrl(QStringLiteral("mysql://db/shop?SSLMode=REQUIRE&trust=1&charset=utf8%2Bx&port=1"));
    QCOMPARE(value(form, 4), QStringLiteral("require"));
    QCOMPARE(form.data(form.index(5), ConnectionFormModel::ValueRole).toBool(), true);
    QCOMPARE(value(form, 1), QStringLiteral("3306")); // not the parameter's
    QCOMPARE(form.unusedUrlParams().join(u' '), QStringLiteral("charset port"));
    QCOMPARE(form.url(), QStringLiteral("mysql://db:3306/shop?charset=utf8%2Bx&port=1"));

    // A value the field does not have is not swallowed.
    form.setUrl(QStringLiteral("mysql://db/shop?sslmode=whatever"));
    QCOMPARE(value(form, 4), QStringLiteral("require"));
    QCOMPARE(form.unusedUrlParams(), QStringList { QStringLiteral("sslmode") });

    // Still there by host, saved and read back.
    form.setByUrl(false);
    form.setValue(0, QStringLiteral("db2"));
    QCOMPARE(form.url(), QStringLiteral("mysql://db2:3306/shop?sslmode=whatever"));
    ConnectionFormModel again;
    fill(again);
    again.setValues(form.values());
    QVERIFY(!again.byUrl());
    QCOMPARE(again.url(), form.url());
    // And removed when the user removes them.
    again.setByUrl(true);
    again.setUrl(QStringLiteral("mysql://db2:3306/shop"));
    again.commitUrl();
    QVERIFY(again.unusedUrlParams().isEmpty());
    QVERIFY(!again.values().contains(QLatin1String(kUrlParamsKey)));
}

void TstConnectionUrl::anInvalidUrlBlocksAndSwitchingLosesNothing()
{
    ConnectionFormModel form;
    fill(form);
    form.setValue(0, QStringLiteral("db"));
    form.setValue(2, QStringLiteral("shop"));
    QVERIFY(form.isValid());
    form.setByUrl(true);
    QVERIFY(form.isValid());
    form.setUrl(QStringLiteral("mysql://other:bad/base"));
    QVERIFY(!form.isValid());
    QVERIFY(!form.urlError().isEmpty());

    // By host: the last good address, and no error.
    form.setByUrl(false);
    QVERIFY(form.isValid());
    QVERIFY(form.urlError().isEmpty());
    QCOMPARE(form.url(), QStringLiteral("mysql://db:3306/shop"));
    // Back: what was being written.
    form.setByUrl(true);
    QCOMPARE(form.url(), QStringLiteral("mysql://other:bad/base"));
    // Unless the fields changed meanwhile.
    form.setByUrl(false);
    form.setValue(2, QStringLiteral("blog"));
    form.setByUrl(true);
    QCOMPARE(form.url(), QStringLiteral("mysql://db:3306/blog"));
    QVERIFY(form.isValid());

    // A port that is not a number does not disappear either.
    form.setByUrl(false);
    form.setValue(1, QStringLiteral("abc"));
    form.setByUrl(true);
    QVERIFY(!form.isValid());
    form.setByUrl(false);
    QCOMPARE(value(form, 1), QStringLiteral("abc"));
}

void TstConnectionUrl::theModeIsSavedWithTheConnection()
{
    ConnectionFormModel form;
    fill(form);
    QVERIFY(!form.values().contains(QLatin1String(kConnectByKey)));
    form.setByUrl(true);
    form.setUrl(QStringLiteral("mysql://[::1]:3307/shop"));
    const QVariantMap saved = form.values();
    QCOMPARE(saved.value(QLatin1String(kConnectByKey)).toString(), QStringLiteral("url"));
    QCOMPARE(saved.value(QStringLiteral("host")).toString(), QStringLiteral("::1"));
    QCOMPARE(saved.value(QStringLiteral("port")).toInt(), 3307);

    ConnectionFormModel again;
    fill(again);
    again.setValues(saved);
    QVERIFY(again.byUrl());
    QVERIFY(!again.isDirty());
    QCOMPARE(again.url(), QStringLiteral("mysql://[::1]:3307/shop"));
    // A connection saved before this existed.
    again.setValues({ { QStringLiteral("host"), QStringLiteral("old") } });
    QVERIFY(!again.byUrl());
    // Another engine starts by host.
    again.setValues(saved);
    fill(again);
    QVERIFY(!again.byUrl());
}

QTEST_MAIN(TstConnectionUrl)
#include "tst_connection_url.moc"
