// Row count of a data tab: the background COUNT on the metadata session, its cancellation and the
// drain that waits for a cancelled count to end. Split from query_controller.cpp.
#include "query_controller.h"

#include "connection_controller.h"
#include "query_controller_text.h"
#include "query_messages_model.h"
#include "schema_tree_model.h"

#include <quarry/table_query.h>

#include <QTimer>

#include <memory>

namespace quarry::ui {

namespace {

// How long a new count waits for the end of a cancelled one before it starts anyway.
constexpr int kDrainMs = 5000;

} // namespace

// ---- row count of a data tab -------------------------------------------------------------------

void QueryController::dropCount(Tab &t)
{
    for (const QMetaObject::Connection &c : std::as_const(t.countLinks))
        disconnect(c);
    t.countLinks.clear();
    t.countSession = nullptr;
    t.countStarted = false;
    t.countValue.reset();
}

void QueryController::stopCount(Tab &t)
{
    t.countAfterDrain = false;
    Session *session = t.countSession;
    if (session == nullptr)
        return;
    session->cancel();
    dropCount(t);
    beginDrain(t, session);
}

void QueryController::beginDrain(Tab &t, Session *session)
{
    if (session == nullptr)
        return;
    t.draining = true;
    const QString id = t.id;
    const quint64 generation = ++t.drainGeneration;
    const auto done = [this, id] { endDrain(id); };
    t.drainLinks.push_back(connect(session, &Session::finished, this, done));
    t.drainLinks.push_back(connect(session, &Session::cancelled, this, done));
    t.drainLinks.push_back(
        connect(session, &Session::failed, this, [done](const Error &) { done(); }));
    t.drainLinks.push_back(connect(session, &QObject::destroyed, this, done));
    // A session that never answers must not block counting for good.
    QTimer::singleShot(kDrainMs, this, [this, id, generation] {
        const Tab *tab = find(id);
        if (tab != nullptr && tab->draining && tab->drainGeneration == generation)
            endDrain(id);
    });
}

void QueryController::endDrain(const QString &tabId)
{
    Tab *t = find(tabId);
    if (t == nullptr || !t->draining)
        return;
    for (const QMetaObject::Connection &c : std::as_const(t->drainLinks))
        disconnect(c);
    t->drainLinks.clear();
    t->draining = false;
    if (t->countAfterDrain) {
        t->countAfterDrain = false;
        t->state->setCount(false, -1, {}); // countRows() starts it afresh
        countRows(tabId);
    }
}

void QueryController::finishCount(Tab &t, const Error *error)
{
    const std::optional<qint64> total = t.countValue;
    dropCount(t);
    if (error != nullptr && error->kind != ErrorKind::Cancelled) {
        t.state->setCount(false, -1, error->message);
        t.state->messages()->append({ QStringLiteral("error"), kindText(error->kind),
                                      error->message, error->detail, 0, 0 });
        announce(t.id, error->message, true);
    } else if (error == nullptr && total) {
        t.state->setCount(false, *total, {});
    } else {
        t.state->setCount(false, -1, {});
        announce(t.id, tr("Counting cancelled"), false);
    }
}

void QueryController::cancelCount(const QString &tabId)
{
    Tab *t = find(tabId);
    if (t == nullptr || !t->state->counting())
        return;
    Session *session = t->countSession;
    t->countValue.reset();
    t->countAfterDrain = false;
    // The session answers with cancelled(); the count is closed here as well so the button is
    // back at once and a late answer cannot be taken for a total.
    finishCount(*t, nullptr);
    if (session != nullptr) {
        session->cancel();
        beginDrain(*t, session);
    }
}

void QueryController::countRows(const QString &tabId)
{
    Tab *t = find(tabId);
    if (t == nullptr || !t->table || t->state->counting())
        return;
    if (t->draining) {
        // The cancelled count has not ended yet: start when it has (endDrain).
        t->countAfterDrain = true;
        t->state->setCount(true, -1, {});
        announce(tabId, tr("Counting rows…"), false);
        return;
    }
    ConnectionController *conns = connections();
    const ISqlDialect *dialect = conns != nullptr ? dialectOf(*t) : nullptr;
    Session *session = nullptr;
    if (conns != nullptr) {
        SchemaTreeModel *tree = conns->tree();
        if (tree->ensureSession(t->connectionId) == SchemaTreeModel::Access::Connected)
            session = tree->metadataSession(t->connectionId);
    }
    if (dialect == nullptr || session == nullptr) {
        const Error notReady { ErrorKind::Connection,
                               tr("The rows cannot be counted now: the connection is not ready "
                                  "in the tree. Try again in a moment."),
                               {},
                               {},
                               {} };
        finishCount(*t, &notReady);
        return;
    }
    TableQuery query;
    query.table = *t->table;
    query.filters = t->filters;
    query.whereExpression = t->whereExpression;
    auto statement = TableQueryBuilder::count(*dialect, query);
    if (!statement) {
        finishCount(*t, &statement.error());
        return;
    }
    statement->fetchSize = 10;
    t->state->setCount(true, -1, {});
    announce(tabId, tr("Counting rows…"), false);
    t->countSession = session;
    t->countStarted = false;
    t->countValue.reset();
    // The session is shared: only what it says after it started this statement is ours.
    t->countLinks.push_back(connect(session, &Session::started, this, [this, id = tabId] {
        if (Tab *tab = find(id); tab != nullptr && tab->countSession != nullptr)
            tab->countStarted = true;
    }));
    t->countLinks.push_back(connect(
        session, &Session::batchReady, this,
        [this, id = tabId](const std::shared_ptr<const ResultBatch> &b) {
            Tab *tab = find(id);
            if (tab == nullptr || !tab->countStarted || !b || b->columns.empty() || b->rowCount < 1)
                return;
            const ColumnBuffer &cell = b->columns[0];
            switch (cell.typeAt(0)) {
            case ValueType::Int64:
            case ValueType::Bool:
                tab->countValue = cell.int64At(0);
                break;
            case ValueType::Double:
                tab->countValue = static_cast<qint64>(cell.doubleAt(0));
                break;
            case ValueType::Null:
                break;
            default: { // some drivers answer a decimal as text
                bool ok = false;
                const qint64 v = QString::fromUtf8(cell.bytesAt(0)).toLongLong(&ok);
                if (ok)
                    tab->countValue = v;
                break;
            }
            }
        }));
    t->countLinks.push_back(connect(session, &Session::finished, this, [this, id = tabId] {
        Tab *tab = find(id);
        if (tab == nullptr || !tab->countStarted)
            return;
        if (tab->countValue) {
            finishCount(*tab, nullptr);
            return;
        }
        const Error none {
            ErrorKind::Internal, tr("The server did not answer the count."), {}, {}, {}
        };
        finishCount(*tab, &none);
    }));
    t->countLinks.push_back(
        connect(session, &Session::failed, this, [this, id = tabId](const Error &e) {
            if (Tab *tab = find(id); tab != nullptr && tab->countStarted)
                finishCount(*tab, &e);
        }));
    t->countLinks.push_back(connect(session, &Session::cancelled, this, [this, id = tabId] {
        if (Tab *tab = find(id); tab != nullptr && tab->countStarted)
            finishCount(*tab, nullptr);
    }));
    t->countLinks.push_back(connect(session, &QObject::destroyed, this, [this, id = tabId] {
        Tab *tab = find(id);
        if (tab == nullptr || tab->countSession == nullptr)
            return;
        tab->countSession = nullptr; // finishCount() must not touch it
        const Error gone { ErrorKind::Connection,
                           tr("The connection was closed before the rows were counted."),
                           {},
                           {},
                           {} };
        finishCount(*tab, &gone);
    }));
    session->execute(*statement);
}

} // namespace quarry::ui
