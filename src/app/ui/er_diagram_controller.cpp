#include "er_diagram_controller.h"

#include "connection_controller.h"
#include "editor_tabs_model.h"
#include "schema_tree_model.h"

#include <QCoreApplication>
#include <QDir>
#include <QPointer>
#include <QSaveFile>
#include <QSettings>
#include <QStandardPaths>
#include <QThreadPool>

#include <algorithm>

namespace quarry::ui {

namespace {

Error makeError(ErrorKind kind, const QString &message)
{
    return Error { kind, message, {}, {}, {} };
}

} // namespace

ErDiagramController::ErDiagramController(QObject *parent)
    : QObject(parent)
{
    m_poll.setInterval(kPollMs);
    connect(&m_poll, &QTimer::timeout, this, &ErDiagramController::retryWaiting);
}

ErDiagramController::~ErDiagramController() = default;

void ErDiagramController::setConnections(ConnectionController *connections)
{
    if (connections == m_connections)
        return;
    m_connections = connections;
    if (m_connections != nullptr) {
        connect(m_connections, &QObject::destroyed, this, [this] { m_connections = nullptr; });
        connect(m_connections->tree(), &SchemaTreeModel::connectedChanged, this,
                &ErDiagramController::retryWaiting);
    }
    emit connectionsChanged();
}

void ErDiagramController::setTabs(EditorTabsModel *tabs)
{
    if (tabs == m_tabs)
        return;
    m_tabs = tabs;
    if (m_tabs != nullptr) {
        connect(m_tabs, &QObject::destroyed, this, [this] { m_tabs = nullptr; });
        connect(m_tabs, &QAbstractItemModel::rowsRemoved, this, [this] { prune(); });
    }
    emit tabsChanged();
}

void ErDiagramController::prune()
{
    if (m_tabs == nullptr)
        return;
    QSet<QString> live;
    for (int i = 0; i < m_tabs->count(); ++i)
        live.insert(m_tabs->idOf(i));
    for (auto it = m_entries.begin(); it != m_entries.end();) {
        if (live.contains(it->first))
            ++it;
        else
            it = m_entries.erase(it);
    }
}

void ErDiagramController::watch(Session *session)
{
    if (m_watched.contains(session))
        return;
    m_watched.insert(session);
    connect(session, &Session::childrenReady, this,
            [this, session](quint64 id, const ObjectPath &, const std::vector<SchemaNode> &nodes) {
                onChildren(session, id, nodes);
            });
    connect(session, &Session::childrenFailed, this,
            [this, session](quint64 id, const ObjectPath &, const Error &error) {
                onChildrenFailed(session, id, error);
            });
    connect(session, &Session::described, this,
            [this, session](quint64 id, const ObjectPath &, const TableDetails &details) {
                onDescribed(session, id, details);
            });
    connect(session, &Session::describeFailed, this,
            [this, session](quint64 id, const ObjectPath &, const Error &error) {
                onDescribeFailed(session, id, error);
            });
    connect(session, &QObject::destroyed, this, [this, session] { onSessionGone(session); });
}

void ErDiagramController::fail(const QString &tabId, Entry &e, const Error &error)
{
    e.state = State::Failed;
    e.error = error;
    e.session = nullptr;
    e.listing.clear();
    e.describing.clear();
    e.queued.clear();
    emit changed(tabId);
}

// ---- reading -----------------------------------------------------------------------------------

void ErDiagramController::start(const QString &tabId, Entry &e)
{
    e = Entry {};
    e.state = State::Loading;
    bool found = false;
    if (m_tabs != nullptr) {
        for (int i = 0; i < m_tabs->count() && !found; ++i) {
            if (m_tabs->idOf(i) != tabId)
                continue;
            const auto scope = m_tabs->diagramOf(i);
            if (!scope)
                break;
            e.scope = *scope;
            e.connectionId = m_tabs->connectionIdOf(i);
            e.scopeName = scope->parts.isEmpty() ? QString() : scope->parts.last();
            found = true;
        }
    }
    if (!found) {
        fail(tabId, e, makeError(ErrorKind::Internal, tr("This tab is not an ER diagram.")));
        return;
    }
    emit changed(tabId);
    if (!askNow(tabId, e) && !m_poll.isActive())
        m_poll.start();
}

// False while the connection of the tree is still opening (the poll asks again).
bool ErDiagramController::askNow(const QString &tabId, Entry &e)
{
    if (m_connections == nullptr) {
        fail(tabId, e, makeError(ErrorKind::Connection, tr("The connection is not available.")));
        return true;
    }
    SchemaTreeModel *tree = m_connections->tree();
    switch (tree->ensureSession(e.connectionId)) {
    case SchemaTreeModel::Access::Connected: {
        Session *session = tree->metadataSession(e.connectionId);
        if (session != nullptr) {
            watch(session);
            e.session = session;
            e.listing.insert(session->children(e.scope));
            return true;
        }
        break;
    }
    case SchemaTreeModel::Access::Opening:
        return false;
    case SchemaTreeModel::Access::NeedsPassword:
        fail(tabId, e,
             makeError(ErrorKind::Connection,
                       tr("The connection asks for its password. Open it in the tree first, then "
                          "try again.")));
        return true;
    case SchemaTreeModel::Access::Unavailable:
        break;
    }
    fail(tabId, e,
         makeError(ErrorKind::Connection,
                   tr("The connection is not open, so the diagram cannot be read.")));
    return true;
}

void ErDiagramController::load(const QString &tabId)
{
    const auto it = m_entries.find(tabId);
    if (it != m_entries.end()
        && (it->second.state == State::Loading || it->second.state == State::Ready))
        return;
    start(tabId, m_entries[tabId]);
}

void ErDiagramController::reload(const QString &tabId)
{
    Entry &e = m_entries[tabId];
    if (e.state == State::Loading)
        return;
    start(tabId, e);
}

void ErDiagramController::retryWaiting()
{
    const bool tick = sender() == &m_poll;
    QStringList waiting;
    for (const auto &entry : m_entries)
        if (entry.second.state == State::Loading && entry.second.session == nullptr)
            waiting.append(entry.first);
    bool stillWaiting = false;
    for (const QString &tabId : std::as_const(waiting)) {
        const auto it = m_entries.find(tabId);
        if (it == m_entries.end())
            continue;
        Entry &e = it->second;
        if (tick)
            e.waitedMs += kPollMs;
        if (askNow(tabId, e))
            continue;
        if (e.waitedMs >= kWaitMs)
            fail(tabId, e,
                 makeError(ErrorKind::Connection,
                           tr("The connection took too long to open, so the diagram cannot be "
                              "read.")));
        else
            stillWaiting = true;
    }
    if (!stillWaiting)
        m_poll.stop();
}

ErDiagramController::Entry *ErDiagramController::entryOf(const Session *session, quint64 id,
                                                         QString *tabId)
{
    for (auto &entry : m_entries) {
        Entry &e = entry.second;
        if (e.state == State::Loading && e.session == session
            && (e.listing.contains(id) || e.describing.contains(id))) {
            *tabId = entry.first;
            return &e;
        }
    }
    return nullptr;
}

void ErDiagramController::onChildren(const Session *session, quint64 id,
                                     const std::vector<SchemaNode> &nodes)
{
    QString tabId;
    Entry *e = entryOf(session, id, &tabId);
    if (e == nullptr || !e->listing.contains(id))
        return;
    e->listing.remove(id);
    // The tree puts tables in folders ("Tables"): look one level into each folder, ask for the
    // tables found directly.
    Session *s = const_cast<Session *>(session); // the same pointer watch() was given
    for (const SchemaNode &node : nodes) {
        if (node.path.kind == ObjectKind::Folder) {
            e->listing.insert(s->children(node.path));
        } else if (node.path.kind == ObjectKind::Table) {
            const QString key = node.path.parts.join(QLatin1Char('\x1f'));
            if (e->paths.contains(key))
                continue;
            e->paths.insert(key, node.path);
            e->order.append(key);
            e->queued.append(node.path);
            ++e->total;
        }
    }
    pump(*e);
    emit changed(tabId);
    maybeFinish(tabId, *e);
}

void ErDiagramController::onChildrenFailed(const Session *session, quint64 id, const Error &error)
{
    QString tabId;
    Entry *e = entryOf(session, id, &tabId);
    if (e != nullptr && e->listing.contains(id))
        fail(tabId, *e, error);
}

void ErDiagramController::onDescribed(const Session *session, quint64 id,
                                      const TableDetails &details)
{
    QString tabId;
    Entry *e = entryOf(session, id, &tabId);
    if (e == nullptr || !e->describing.contains(id))
        return;
    e->details.insert(e->describing.take(id), details);
    ++e->done;
    pump(*e);
    maybeFinish(tabId, *e);
}

void ErDiagramController::onDescribeFailed(const Session *session, quint64 id, const Error &error)
{
    QString tabId;
    Entry *e = entryOf(session, id, &tabId);
    if (e != nullptr && e->describing.contains(id))
        skip(tabId, *e, id, error);
}

// One table that cannot be described (no permission, a broken view of the catalog) does not
// sink the diagram: it is left out and listed. Only when no table could be read is it a failure.
void ErDiagramController::skip(const QString &tabId, Entry &e, quint64 id, const Error &error)
{
    const QString key = e.describing.take(id);
    if (e.skipped.isEmpty())
        e.firstError = error;
    e.skipped.append(e.paths.value(key).parts.join(QLatin1Char('.')));
    e.order.removeAll(key);
    ++e.done;
    pump(e);
    maybeFinish(tabId, e);
}

// Keeps at most kMaxDescribing describe() requests on the shared metadata session.
void ErDiagramController::pump(Entry &e)
{
    if (e.session == nullptr)
        return;
    Session *s = const_cast<Session *>(e.session); // the same pointer watch() was given
    while (!e.queued.isEmpty() && e.describing.size() < kMaxDescribing) {
        const ObjectPath path = e.queued.takeFirst();
        e.describing.insert(s->describe(path), path.parts.join(QLatin1Char('\x1f')));
    }
}

void ErDiagramController::maybeFinish(const QString &tabId, Entry &e)
{
    if (e.listing.isEmpty() && e.describing.isEmpty() && e.queued.isEmpty()) {
        if (e.order.isEmpty() && !e.skipped.isEmpty())
            fail(tabId, e, e.firstError);
        else
            finish(tabId, e);
    }
}

void ErDiagramController::finish(const QString &tabId, Entry &e)
{
    // The box is named after the table; two tables with the same name in different schemas get
    // their qualified name so they do not collapse into one.
    QHash<QString, int> uses;
    for (const QString &key : std::as_const(e.order))
        ++uses[e.paths.value(key).parts.last()];
    QHash<QString, QString> labelOf;
    for (const QString &key : std::as_const(e.order)) {
        const QStringList &parts = e.paths.value(key).parts;
        labelOf.insert(key, uses.value(parts.last()) > 1 ? parts.join(QLatin1Char('.'))
                                                         : parts.last());
    }
    QStringList keys = e.order;
    std::sort(keys.begin(), keys.end(), [&labelOf](const QString &a, const QString &b) {
        return labelOf.value(a).compare(labelOf.value(b), Qt::CaseInsensitive) < 0;
    });
    // The table a foreign key points to: the same full path, else the same name next to the
    // referencing table, else the only table with that name.
    const auto target = [&](const QString &fromKey, const QStringList &ref) -> QString {
        if (ref.isEmpty())
            return {};
        const QString exact = ref.join(QLatin1Char('\x1f'));
        if (labelOf.contains(exact))
            return labelOf.value(exact);
        const QStringList from = e.paths.value(fromKey).parts;
        QString found;
        for (const QString &key : std::as_const(e.order)) {
            const QStringList &parts = e.paths.value(key).parts;
            if (parts.last() != ref.last())
                continue;
            if (parts.mid(0, parts.size() - 1) == from.mid(0, from.size() - 1))
                return labelOf.value(key);
            if (found.isEmpty())
                found = labelOf.value(key);
        }
        return found.isEmpty() ? ref.last() : found;
    };
    QList<ErTable> tables;
    QList<ErRelation> relations;
    for (const QString &key : std::as_const(keys)) {
        const QString &name = labelOf.value(key);
        const TableDetails &d = e.details.value(key);
        QSet<QString> fkColumns;
        for (const ForeignKeyDef &fk : d.foreignKeys) {
            for (const QString &c : fk.columns)
                fkColumns.insert(c);
            if (fk.referencedTable.parts.isEmpty())
                continue;
            relations.append({ fk.name, name, fk.columns, target(key, fk.referencedTable.parts),
                               fk.referencedColumns });
        }
        ErTable t;
        t.name = name;
        const QStringList pk = d.primaryKey.value_or(QStringList());
        for (const ColumnDef &c : d.columns)
            t.columns.append({ c.name, c.nativeType, pk.contains(c.name), fkColumns.contains(c.name) });
        tables.append(std::move(t));
    }
    e.diagram = ErDiagram::build(std::move(tables), std::move(relations));
    e.state = State::Ready;
    e.session = nullptr;
    emit changed(tabId);
    QString text = tr("Diagram ready: %n table(s), %1 relation(s).", nullptr,
                      static_cast<int>(e.diagram.tables().size()))
                       .arg(e.diagram.relations().size());
    if (!e.skipped.isEmpty())
        text += QLatin1Char(' ') + tr("%n table(s) could not be read and are left out.", nullptr,
                                      static_cast<int>(e.skipped.size()));
    emit announcement(text, false);
}

void ErDiagramController::onSessionGone(const Session *session)
{
    m_watched.remove(session);
    const Error gone = makeError(ErrorKind::Connection,
                                 tr("The connection was closed before the diagram was read."));
    QStringList failed;
    for (const auto &entry : m_entries)
        if (entry.second.state == State::Loading && entry.second.session == session)
            failed.append(entry.first);
    for (const QString &tabId : std::as_const(failed))
        fail(tabId, m_entries[tabId], gone);
}

// ---- what the views show -----------------------------------------------------------------------

QVariantMap ErDiagramController::infoOf(const QString &tabId) const
{
    const auto it = m_entries.find(tabId);
    QVariantMap info;
    if (it == m_entries.end()) {
        info.insert(QStringLiteral("state"), QStringLiteral("idle"));
        return info;
    }
    const Entry &e = it->second;
    const char *state = e.state == State::Loading ? "loading"
        : e.state == State::Ready                 ? "ready"
        : e.state == State::Failed                ? "failed"
                                                  : "idle";
    info.insert(QStringLiteral("state"), QLatin1String(state));
    info.insert(QStringLiteral("message"), e.error.message);
    info.insert(QStringLiteral("detail"), e.error.detail);
    info.insert(QStringLiteral("scope"), e.scopeName);
    info.insert(QStringLiteral("progress"), tr("%1 of %2").arg(e.done).arg(e.total));
    if (e.state == State::Ready) {
        info.insert(QStringLiteral("skipped"), QVariant(QStringList(e.skipped)));
        info.insert(QStringLiteral("tableCount"), static_cast<int>(e.diagram.tables().size()));
        info.insert(QStringLiteral("relationCount"),
                    static_cast<int>(e.diagram.relations().size()));
        info.insert(QStringLiteral("width"), e.diagram.size().width());
        info.insert(QStringLiteral("height"), e.diagram.size().height());
        info.insert(QStringLiteral("metrics"),
                    QVariantMap { { QStringLiteral("header"), ErDiagram::kHeaderHeight },
                                  { QStringLiteral("row"), ErDiagram::kRowHeight },
                                  { QStringLiteral("pad"), ErDiagram::kPadding } });
        info.insert(QStringLiteral("tables"), e.diagram.tableList());
        info.insert(QStringLiteral("relations"), e.diagram.relationList());
        info.insert(QStringLiteral("edges"), e.diagram.edgeList());
    }
    return info;
}

QString ErDiagramController::svgOf(const QString &tabId) const
{
    const auto it = m_entries.find(tabId);
    return it != m_entries.end() && it->second.state == State::Ready ? it->second.diagram.toSvg()
                                                                     : QString();
}

QString ErDiagramController::localPath(const QString &urlOrPath) const
{
    const QUrl url(urlOrPath);
    return url.isLocalFile() ? url.toLocalFile() : urlOrPath;
}

QUrl ErDiagramController::defaultUrl(const QString &tabId, const QString &extension) const
{
    const auto it = m_entries.find(tabId);
    QString name = it != m_entries.end() ? it->second.scopeName : QString();
    for (const QChar bad : QStringLiteral("\\/:*?\"<>|"))
        name.replace(bad, QLatin1Char('_'));
    name = name.trimmed();
    if (name.isEmpty())
        name = QStringLiteral("diagram");
    QString folder = QSettings().value(QStringLiteral("export/directory")).toString();
    if (folder.isEmpty() || !QDir(folder).exists()) {
        folder = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
        if (folder.isEmpty())
            folder = QDir::homePath();
    }
    return QUrl::fromLocalFile(QDir(folder).filePath(name + QLatin1Char('.') + extension));
}

// NOLINTBEGIN(clang-analyzer-cplusplus.NewDelete): QPointer false positive
// Writes on the thread pool; `write` returns the error text ("" when the file was written).
void ErDiagramController::writeAsync(const QString &tabId, const QString &local,
                                     std::function<QString()> write)
{
    QPointer<ErDiagramController> self(this);
    QThreadPool::globalInstance()->start([self, tabId, local, write = std::move(write)] {
        const QString message = write();
        QMetaObject::invokeMethod(
            qApp,
            [self, tabId, local, message] {
                if (self)
                    emit self->exported(tabId, local, message);
            },
            Qt::QueuedConnection);
    });
}

QVariantMap ErDiagramController::exportSvg(const QString &tabId, const QString &path)
{
    const QUrl url(path);
    const QString local = url.isLocalFile() ? url.toLocalFile() : path;
    if (local.trimmed().isEmpty())
        return { { QStringLiteral("started"), false },
                 { QStringLiteral("message"), tr("Choose a file to export to.") } };
    const QString svg = svgOf(tabId);
    if (svg.isEmpty())
        return { { QStringLiteral("started"), false },
                 { QStringLiteral("message"), tr("The diagram is not loaded yet.") } };
    writeAsync(tabId, local, [local, svg] {
        QSaveFile file(local);
        if (!file.open(QIODevice::WriteOnly))
            return tr("The file could not be written: %1").arg(file.errorString());
        file.write(svg.toUtf8());
        if (!file.commit())
            return tr("The file could not be written: %1").arg(file.errorString());
        return QString();
    });
    return { { QStringLiteral("started"), true }, { QStringLiteral("message"), QString() } };
}

QVariantMap ErDiagramController::exportPng(const QString &tabId, const QString &path,
                                           const QImage &image)
{
    const QUrl url(path);
    const QString local = url.isLocalFile() ? url.toLocalFile() : path;
    if (local.trimmed().isEmpty())
        return { { QStringLiteral("started"), false },
                 { QStringLiteral("message"), tr("Choose a file to export to.") } };
    if (image.isNull())
        return { { QStringLiteral("started"), false },
                 { QStringLiteral("message"),
                   tr("The diagram is too large to export as a PNG. Export it as SVG instead.") } };
    // The encode and the disk write stay off the UI thread; the image is copied (shared data).
    writeAsync(tabId, local, [local, image] {
        QSaveFile file(local);
        if (!file.open(QIODevice::WriteOnly))
            return tr("The file could not be written: %1").arg(file.errorString());
        if (!image.save(&file, "PNG"))
            return tr("The file could not be written: %1").arg(file.errorString());
        if (!file.commit())
            return tr("The file could not be written: %1").arg(file.errorString());
        return QString();
    });
    return { { QStringLiteral("started"), true }, { QStringLiteral("message"), QString() } };
}
// NOLINTEND(clang-analyzer-cplusplus.NewDelete)

} // namespace quarry::ui
