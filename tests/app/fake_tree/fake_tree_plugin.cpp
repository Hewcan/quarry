#include <quarry/provider_api.h>

#include <QObject>

#include <atomic>

// A test-only engine ("FakeTree") that lists what SQLite cannot: several databases, a database
// with a schema, relations that arrive mixed (tables, views, a materialized view, a sequence),
// the indexes of a whole database and the server's users. Which tree it answers:
//   (root)             alpha, beta, gamma           (databases)
//   {alpha}            customers, orders (tables), recent_orders (view), totals (materialized
//                      view), seq_orders (sequence)
//   {beta}             nothing
//   {gamma}            the schema "public"
//   {gamma, public}    accounts (table), account_view (view)
//   {<db>[, schema], "Indexes"}   the indexes of alpha and of gamma.public
//   {alpha, "Sequences" | "Functions" | "Procedures" | "Triggers"}   one object of each kind, but
//                      10 000 functions when the connection's "users" value is "many"
//   {"Users"}          admin, reader; an Error when the connection's "users" value is "fail", and a
//                      lost connection the first time it is "drop"
// execute("lose") answers with a lost connection.
namespace {

using namespace quarry;

// Across connections: the reopened session is another one.
std::atomic<bool> usersDropped { false };

class FakeDialect : public ISqlDialect
{
public:
    QString quoteIdentifier(QStringView name) const override { return name.toString(); }
    QString quoteLiteral(QStringView text) const override { return text.toString(); }
    QString highlightingDefinition() const override { return QStringLiteral("SQL"); }
    QStringList keywords() const override { return {}; }
    QStringList builtinFunctions() const override { return {}; }
    std::vector<StatementRange> splitStatements(QStringView script) const override
    {
        return { StatementRange { 0, script.size() } };
    }
    QString limitClause(qint64, qint64) const override { return {}; }
    QString placeholder(int) const override { return QStringLiteral("?"); }
    QString qualifiedName(const ObjectPath &) const override { return {}; }
    std::optional<QString> rowIdentifier() const override { return std::nullopt; }
};

SchemaNode node(QStringList parts, ObjectKind kind, const QString &name, bool hasChildren,
                const QString &detail = {})
{
    SchemaNode out;
    out.path = ObjectPath { std::move(parts), kind };
    out.name = name;
    out.hasChildren = hasChildren;
    out.detail = detail;
    return out;
}

class FakeConnection : public IConnection
{
public:
    FakeConnection(bool failUsers, bool dropUsers, bool manyFunctions)
        : m_failUsers(failUsers)
        , m_dropUsers(dropUsers)
        , m_manyFunctions(manyFunctions)
    { }

    Result<ServerInfo> open(const CancellationToken &) override
    {
        m_open = true;
        ServerInfo info;
        info.product = QStringLiteral("FakeTree");
        info.version = QStringLiteral("1.0");
        return info;
    }
    void close() override { m_open = false; }
    bool isOpen() const override { return m_open; }

    Result<std::vector<SchemaNode>> children(const ObjectPath &parent,
                                             const CancellationToken &) override
    {
        const QStringList &p = parent.parts;
        std::vector<SchemaNode> out;
        if (p.isEmpty()) {
            for (const char *db : { "alpha", "beta", "gamma" }) {
                const QString name = QLatin1String(db);
                out.push_back(node({ name }, ObjectKind::Database, name, true));
            }
            return out;
        }
        if (parent.kind == ObjectKind::Folder && p == QStringList { QStringLiteral("Users") }) {
            if (m_dropUsers && !usersDropped.exchange(true))
                return fail(lost());
            if (m_failUsers)
                return fail(Error { ErrorKind::Permission,
                                    QStringLiteral("Not allowed to list the users."),
                                    QStringLiteral("permission denied for table users"),
                                    {},
                                    {} });
            out.push_back(node({ QStringLiteral("Users"), QStringLiteral("admin") },
                               ObjectKind::User, QStringLiteral("admin"), false,
                               QStringLiteral("superuser")));
            out.push_back(node({ QStringLiteral("Users"), QStringLiteral("reader") },
                               ObjectKind::User, QStringLiteral("reader"), false,
                               QStringLiteral("can log in")));
            return out;
        }
        if (parent.kind == ObjectKind::Folder && p.last() == QLatin1String("Indexes")
            && (p.size() == 2 || p.size() == 3)) {
            if (p.first() == QLatin1String("alpha") && p.size() == 2) {
                out.push_back(node({ QStringLiteral("alpha"), QStringLiteral("customers"),
                                     QStringLiteral("customers_name_idx") },
                                   ObjectKind::Index, QStringLiteral("customers_name_idx"), false,
                                   QStringLiteral("customers (name)")));
                out.push_back(node({ QStringLiteral("alpha"), QStringLiteral("orders"),
                                     QStringLiteral("orders_date_idx") },
                                   ObjectKind::Index, QStringLiteral("orders_date_idx"), false,
                                   QStringLiteral("orders (placed_on) unique")));
            } else if (p.first() == QLatin1String("gamma") && p.size() == 3) {
                out.push_back(node({ QStringLiteral("gamma"), QStringLiteral("public"),
                                     QStringLiteral("accounts"), QStringLiteral("accounts_pkey") },
                                   ObjectKind::Index, QStringLiteral("accounts_pkey"), false,
                                   QStringLiteral("accounts (id) unique")));
            }
            return out;
        }
        if (parent.kind == ObjectKind::Folder && p.size() == 2
            && p.first() == QLatin1String("alpha")) {
            const auto add = [&](ObjectKind kind, const QString &name, const QString &detail) {
                out.push_back(node({ p.first(), name }, kind, name, false, detail));
            };
            if (p.last() == QLatin1String("Sequences")) {
                add(ObjectKind::Sequence, QStringLiteral("invoice_seq"), QStringLiteral("bigint"));
            } else if (p.last() == QLatin1String("Functions")) {
                add(ObjectKind::Function, QStringLiteral("add_tax(integer)"),
                    QStringLiteral("integer"));
                for (int i = 1; m_manyFunctions && i < 10'000; ++i)
                    add(ObjectKind::Function, QStringLiteral("fn_%1()").arg(i),
                        QStringLiteral("integer"));
            } else if (p.last() == QLatin1String("Procedures")) {
                add(ObjectKind::Procedure, QStringLiteral("refresh_stats()"), {});
            } else if (p.last() == QLatin1String("Triggers")) {
                out.push_back(node({ p.first(), QStringLiteral("customers"),
                                     QStringLiteral("customers_audit") },
                                   ObjectKind::Trigger, QStringLiteral("customers_audit"), false,
                                   QStringLiteral("customers")));
            }
            return out;
        }
        if (parent.kind == ObjectKind::Database && p.size() == 1) {
            const QString db = p.first();
            if (db == QLatin1String("alpha")) {
                out.push_back(node({ db, QStringLiteral("customers") }, ObjectKind::Table,
                                   QStringLiteral("customers"), true));
                out.push_back(node({ db, QStringLiteral("orders") }, ObjectKind::Table,
                                   QStringLiteral("orders"), true));
                out.push_back(node({ db, QStringLiteral("recent_orders") }, ObjectKind::View,
                                   QStringLiteral("recent_orders"), true));
                out.push_back(node({ db, QStringLiteral("totals") }, ObjectKind::MaterializedView,
                                   QStringLiteral("totals"), true));
                out.push_back(node({ db, QStringLiteral("seq_orders") }, ObjectKind::Sequence,
                                   QStringLiteral("seq_orders"), false));
            } else if (db == QLatin1String("gamma")) {
                out.push_back(node({ db, QStringLiteral("public") }, ObjectKind::Schema,
                                   QStringLiteral("public"), true));
            }
            return out;
        }
        if (parent.kind == ObjectKind::Schema && p.size() == 2) {
            out.push_back(node({ p.at(0), p.at(1), QStringLiteral("accounts") }, ObjectKind::Table,
                               QStringLiteral("accounts"), true));
            out.push_back(node({ p.at(0), p.at(1), QStringLiteral("account_view") },
                               ObjectKind::View, QStringLiteral("account_view"), true));
            return out;
        }
        return out;
    }
    Result<TableDetails> describe(const ObjectPath &, const CancellationToken &) override
    {
        return fail(Error { ErrorKind::Unsupported, QStringLiteral("Unsupported."), {}, {}, {} });
    }
    Result<std::unique_ptr<IResultStream>> execute(const Statement &statement,
                                                   const CancellationToken &) override
    {
        if (statement.sql.startsWith(QLatin1String("lose")))
            return fail(lost());
        return fail(Error { ErrorKind::Unsupported, QStringLiteral("Unsupported."), {}, {}, {} });
    }
    void requestCancel() override { }
    Result<void> begin() override { return unsupported(); }
    Result<void> commit() override { return unsupported(); }
    Result<void> rollback() override { return unsupported(); }

private:
    static Error lost()
    {
        return Error { ErrorKind::Connection, QStringLiteral("The server went away."), {}, {}, {} };
    }
    static Unexpected unsupported()
    {
        return fail(Error { ErrorKind::Unsupported, QStringLiteral("Unsupported."), {}, {}, {} });
    }
    bool m_failUsers;
    bool m_dropUsers;
    bool m_manyFunctions;
    bool m_open = false;
};

class FakeProvider : public IDatabaseProvider
{
public:
    ProviderInfo info() const override
    {
        return { QStringLiteral("fake_tree"), QStringLiteral("FakeTree"), QVersionNumber(0, 1, 0),
                 Capabilities(Capability::MultipleDatabases | Capability::Schemas
                              | Capability::Users | Capability::SwitchDatabase
                              | Capability::Routines | Capability::Sequences
                              | Capability::Triggers) };
    }
    std::vector<ConnectionField> connectionFields() const override { return {}; }
    const ISqlDialect &dialect() const override { return m_dialect; }
    std::unique_ptr<IConnection> createConnection(const ConnectionConfig &config,
                                                  const Secrets &) const override
    {
        const QString users = config.values.value(QStringLiteral("users")).toString();
        return std::make_unique<FakeConnection>(users == QLatin1String("fail"),
                                                users == QLatin1String("drop"),
                                                users == QLatin1String("many"));
    }

private:
    FakeDialect m_dialect;
};

} // namespace

class FakeTreePlugin : public QObject, public quarry::IProviderPlugin
{
    Q_OBJECT
    Q_PLUGIN_METADATA(IID QUARRY_PROVIDER_IID FILE "fake_tree.json")
    Q_INTERFACES(quarry::IProviderPlugin)

public:
    std::unique_ptr<quarry::IDatabaseProvider> createProvider() override
    {
        return std::make_unique<FakeProvider>();
    }
};

#include "fake_tree_plugin.moc"
