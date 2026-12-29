#include "editor_tabs_model.h"

#include "connection_controller.h"
#include "migration_name.h"

#include <quarry/connection_store.h>
#include <quarry/provider_api.h>

#include <QCoreApplication>
#include <QFile>
#include <QFileInfo>
#include <QPointer>
#include <QSaveFile>
#include <QSet>
#include <QStringDecoder>
#include <QThreadPool>

#include <algorithm>
#include <iterator>

namespace quarry::ui {

namespace {

QString toId(const QUuid &id)
{
    return id.toString(QUuid::WithoutBraces);
}

// [db] is a database, [db, schema] a schema, in the tree of every provider.
ObjectPath scopeOf(const QStringList &parts)
{
    return ObjectPath { parts, parts.size() == 1 ? ObjectKind::Database : ObjectKind::Schema };
}

std::optional<ObjectKind> kindFromName(const QString &kind)
{
    if (kind == QLatin1String("table"))
        return ObjectKind::Table;
    if (kind == QLatin1String("view"))
        return ObjectKind::View;
    if (kind == QLatin1String("materializedView"))
        return ObjectKind::MaterializedView;
    return std::nullopt;
}

// A structure tab also shows the objects that only have a DDL (H30).
std::optional<ObjectKind> structureKindFromName(const QString &kind)
{
    if (kind == QLatin1String("sequence"))
        return ObjectKind::Sequence;
    if (kind == QLatin1String("function"))
        return ObjectKind::Function;
    if (kind == QLatin1String("procedure"))
        return ObjectKind::Procedure;
    if (kind == QLatin1String("trigger"))
        return ObjectKind::Trigger;
    return kindFromName(kind);
}

} // namespace

EditorTabsModel::EditorTabsModel(QObject *parent)
    : QAbstractListModel(parent)
{
    m_writer.setMaxThreadCount(1);
    m_saveTimer.setSingleShot(true);
    m_saveTimer.setInterval(kDefaultSaveDelayMs);
    connect(&m_saveTimer, &QTimer::timeout, this, &EditorTabsModel::flush);
    m_splitTimer.setSingleShot(true);
    m_splitTimer.setInterval(kDefaultSplitDelayMs);
    connect(&m_splitTimer, &QTimer::timeout, this, [this] {
        for (int i = 0; i < count(); ++i) {
            Tab &tab = m_tabs[static_cast<std::size_t>(i)];
            if (tab.stale) {
                split(tab);
                emit statementsChanged(i);
            }
        }
    });
}

EditorTabsModel::~EditorTabsModel()
{
    flush(); // the store (a child, destroyed next) finishes the queued writes
}

void EditorTabsModel::setDatabasePath(const QString &path)
{
    if (path == m_databasePath)
        return;
    m_databasePath = path;
    emit configChanged();
}

void EditorTabsModel::setConnections(ConnectionController *connections)
{
    if (connections == m_connections)
        return;
    if (m_connections) {
        m_connections->disconnect(this);
        m_connections->model()->disconnect(this);
    }
    m_connections = connections;
    if (m_connections) {
        ConnectionListModel *list = m_connections->model();
        connect(list, &ConnectionListModel::modelReset, this,
                &EditorTabsModel::connectionsRefreshed);
        connect(list, &ConnectionListModel::countChanged, this,
                &EditorTabsModel::connectionsRefreshed);
        connect(list, &ConnectionListModel::dataChanged, this,
                &EditorTabsModel::connectionsRefreshed);
        connect(list, &ConnectionListModel::rowsMoved, this,
                &EditorTabsModel::connectionsRefreshed);
        connect(m_connections, &ConnectionController::connectionRemoved, this,
                &EditorTabsModel::onConnectionRemoved);
        connect(m_connections, &QObject::destroyed, this, [this] { m_connections = nullptr; });
    }
    emit configChanged();
}

// ---- model -------------------------------------------------------------------------------------

int EditorTabsModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : count();
}

QVariant EditorTabsModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || !valid(index.row()))
        return {};
    const Tab &tab = m_tabs[static_cast<std::size_t>(index.row())];
    QString connection = tab.data.connectionId ? toId(*tab.data.connectionId) : QString();
    switch (role) {
    case IdRole:
        return toId(tab.data.id);
    case TitleRole:
        return tab.data.title;
    case DisplayTitleRole:
        return tab.migration.isEmpty() ? tab.data.title : shortMigrationName(tab.data.title);
    case ModifiedRole:
        return isModified(index.row());
    case DatabaseRole:
        return tab.data.database;
    case ConnectionIdRole:
        return connection;
    case DefinitionRole:
        return definitionOf(index.row());
    case TabKindRole:
        return tab.table               ? QStringLiteral("data")
            : tab.structure            ? QStringLiteral("structure")
            : tab.diagram              ? QStringLiteral("diagram")
            : !tab.migration.isEmpty() ? QStringLiteral("migration")
                                       : QStringLiteral("query");
    case ConnectionNameRole:
    case ColorIndexRole:
    case ProductionRole: {
        const int row = (m_connections && !connection.isEmpty())
            ? m_connections->model()->indexOf(connection)
            : -1;
        if (row < 0)
            return role == ColorIndexRole ? QVariant(-1)
                : role == ProductionRole  ? QVariant(false)
                                          : QVariant(QString());
        const auto list = m_connections->model();
        return list->data(list->index(row),
                          role == ConnectionNameRole   ? ConnectionListModel::NameRole
                              : role == ColorIndexRole ? ConnectionListModel::ColorIndexRole
                                                       : ConnectionListModel::ProductionRole);
    }
    default:
        return {};
    }
}

QHash<int, QByteArray> EditorTabsModel::roleNames() const
{
    return {
        { IdRole, "tabId" },
        { TitleRole, "title" },
        { DisplayTitleRole, "displayTitle" },
        { ModifiedRole, "modified" },
        { ConnectionIdRole, "connectionId" },
        { DatabaseRole, "database" },
        { ConnectionNameRole, "connectionName" },
        { ColorIndexRole, "colorIndex" },
        { ProductionRole, "production" },
        { DefinitionRole, "definition" },
        { TabKindRole, "tabKind" },
    };
}

void EditorTabsModel::connectionsRefreshed()
{
    if (m_tabs.empty())
        return;
    emit dataChanged(index(0), index(count() - 1),
                     { ConnectionNameRole, ColorIndexRole, ProductionRole, DefinitionRole });
    // The engine may have become reachable (or not) since the statements were split.
    for (Tab &tab : m_tabs)
        tab.computed = false;
    if (valid(m_current))
        emit statementsChanged(m_current);
    requestPendingData(); // the connection of a restored data tab may have just been loaded
}

void EditorTabsModel::setShownTabs(const QStringList &tabIds)
{
    m_shownTabs = tabIds;
    requestPendingData();
}

void EditorTabsModel::requestPendingData()
{
    requestPendingData(m_current);
    for (const QString &id : std::as_const(m_shownTabs)) {
        if (const int row = rowOfId(id); row != m_current)
            requestPendingData(row);
    }
}

void EditorTabsModel::requestPendingData(int row)
{
    if (!valid(row))
        return;
    Tab &tab = m_tabs[static_cast<std::size_t>(row)];
    if (!tab.dataPending || !tab.table || !tab.data.connectionId)
        return;
    // Before the connection list is loaded the profile is not there to read yet.
    if (m_connections && m_connections->model()->indexOf(toId(*tab.data.connectionId)) < 0)
        return;
    tab.dataPending = false;
    emit dataRequested(toId(tab.data.id));
}

void EditorTabsModel::onConnectionRemoved(const QString &id)
{
    const QUuid uuid = QUuid::fromString(id);
    for (int i = 0; i < count(); ++i) {
        Tab &tab = m_tabs[static_cast<std::size_t>(i)];
        if (tab.data.connectionId != uuid)
            continue;
        // quarry.db already forgot it (ON DELETE SET NULL); saving it again would be refused.
        tab.data.connectionId.reset();
        tab.computed = false;
        emit dataChanged(index(i), index(i),
                         { ConnectionIdRole, ConnectionNameRole, ColorIndexRole, ProductionRole,
                           DefinitionRole });
        emit statementsChanged(i);
    }
}

// ---- store -------------------------------------------------------------------------------------

void EditorTabsModel::ensureStore()
{
    if (m_store)
        return;
    m_store = new EditorTabStore(
        m_databasePath.isEmpty() ? ConnectionStore::defaultDatabasePath() : m_databasePath, this);
    connect(m_store, &EditorTabStore::loaded, this, &EditorTabsModel::onLoaded);
    connect(m_store, &EditorTabStore::failed, this, &EditorTabsModel::onStoreFailed);
}

void EditorTabsModel::start()
{
    if (m_started)
        return;
    m_started = true;
    ensureStore();
    m_store->load();
}

void EditorTabsModel::onLoaded(const QList<EditorTab> &stored)
{
    if (m_loaded)
        return;
    m_loaded = true;
    // A tab the user opened before the load ended is already in the list (and in the store).
    std::vector<Tab> restored;
    int restoredCurrent = 0;
    for (const EditorTab &t : stored) {
        const bool known
            = std::ranges::any_of(m_tabs, [&](const Tab &o) { return o.data.id == t.id; });
        if (known)
            continue;
        Tab tab;
        tab.data = t;
        if (t.kind == QLatin1String("diagram")) {
            if (t.objectParts.isEmpty() || !t.connectionId) {
                ensureStore();
                m_store->remove(t.id);
                continue;
            }
            tab.diagram = scopeOf(t.objectParts);
        } else if (t.kind == QLatin1String("data") || t.kind == QLatin1String("structure")) {
            const auto kind = t.kind == QLatin1String("data") ? kindFromName(t.objectKind)
                                                              : structureKindFromName(t.objectKind);
            // The connection was deleted (the store cleared it) or the row is damaged: no tab.
            if (!kind || t.objectParts.isEmpty() || !t.connectionId) {
                ensureStore();
                m_store->remove(t.id);
                continue;
            }
            const ObjectPath object { t.objectParts, *kind };
            if (t.kind == QLatin1String("data")) {
                tab.table = object;
                tab.dataPending = true;
            } else {
                tab.structure = object;
            }
        }
        if (t.current)
            restoredCurrent = static_cast<int>(restored.size());
        restored.push_back(std::move(tab));
    }
    const bool hadTabs = !m_tabs.empty();
    if (!restored.empty()) {
        const int n = static_cast<int>(restored.size());
        beginInsertRows({}, 0, n - 1);
        m_tabs.insert(m_tabs.begin(), std::make_move_iterator(restored.begin()),
                      std::make_move_iterator(restored.end()));
        endInsertRows();
        emit countChanged();
        m_current = hadTabs ? m_current + n : restoredCurrent;
        if (hadTabs)
            renumber();
        emit currentIndexChanged();
    }
    emit loadedChanged();
    if (!restored.empty() && hadTabs)
        storeCurrent(); // the tab the user chose while the store was loading is the current one
    if (!restored.empty())
        requestPendingData();
    openSqlFiles(m_pendingFilesConnection, std::exchange(m_pendingFiles, {}));
}

void EditorTabsModel::onStoreFailed(const Error &error)
{
    emit failed(error.message, error.detail);
}

void EditorTabsModel::saveNow(int row)
{
    if (!valid(row) || !m_tabs[static_cast<std::size_t>(row)].stored())
        return;
    ensureStore();
    Tab &tab = m_tabs[static_cast<std::size_t>(row)];
    tab.data.position = row;
    tab.dirty = false;
    m_store->save(tab.data);
}

void EditorTabsModel::markDirty(int row)
{
    if (!m_tabs[static_cast<std::size_t>(row)].stored())
        return;
    m_tabs[static_cast<std::size_t>(row)].dirty = true;
    m_saveTimer.start();
}

void EditorTabsModel::flush()
{
    m_saveTimer.stop();
    for (int i = 0; i < count(); ++i)
        if (m_tabs[static_cast<std::size_t>(i)].dirty)
            saveNow(i);
}

// Positions follow the rows; the tabs that moved are saved with the next batch.
void EditorTabsModel::renumber()
{
    for (int i = 0; i < count(); ++i) {
        Tab &tab = m_tabs[static_cast<std::size_t>(i)];
        if (tab.data.position != i) {
            tab.data.position = i;
            markDirty(i);
        }
    }
}

// ---- tabs --------------------------------------------------------------------------------------

QString EditorTabsModel::nextTitle() const
{
    QSet<QString> used;
    for (const Tab &tab : m_tabs)
        used.insert(tab.data.title);
    for (int n = 1;; ++n) {
        const QString title = tr("Query %1").arg(n);
        if (!used.contains(title))
            return title;
    }
}

int EditorTabsModel::openTab(const QString &treeConnectionId)
{
    return openTabWithText(treeConnectionId, {});
}

int EditorTabsModel::openTabWithText(const QString &treeConnectionId, const QString &text)
{
    return addQueryTab(treeConnectionId, text, nextTitle());
}

QString EditorTabsModel::uniqueTitle(const QString &name) const
{
    QSet<QString> used;
    for (const Tab &tab : m_tabs)
        used.insert(tab.data.title);
    QString title = name;
    for (int n = 2; used.contains(title); ++n)
        title = QStringLiteral("%1 (%2)").arg(name).arg(n);
    return title;
}

namespace {
struct SqlFile
{
    QString path;
    QString name;
    QString text;
    bool read = false;
    bool tooBig = false;
    QString detail;
};

SqlFile readSqlFile(const QUrl &url)
{
    const QString path = url.isLocalFile() ? url.toLocalFile() : url.toString();
    SqlFile out;
    out.path = QFileInfo(path).absoluteFilePath();
    out.name = QFileInfo(path).fileName();
    QFile file(path);
    if (!QFileInfo(path).isFile() || !file.open(QIODevice::ReadOnly)) {
        out.detail = path + QLatin1String(": ") + file.errorString();
        return out;
    }
    const QByteArray bytes = file.read(EditorTabsModel::kMaxSqlFileBytes + 1);
    if (bytes.size() > EditorTabsModel::kMaxSqlFileBytes) {
        out.tooBig = true;
        out.detail = path;
        return out;
    }
    // A BOM decides (SSMS saves UTF-16); without one UTF-8, else the system's encoding.
    const auto bom = QStringConverter::encodingForData(bytes);
    QStringDecoder decoder(bom.value_or(QStringConverter::Utf8));
    out.text = decoder.decode(bytes);
    if (!bom && decoder.hasError())
        out.text = QString::fromLocal8Bit(bytes);
    out.text.replace(QLatin1String("\r\n"), QLatin1String("\n"));
    out.read = true;
    return out;
}
struct SqlWrite
{
    bool written = false;
    bool conflict = false;
    QString detail;
};

// Keeps the encoding, BOM and line endings of the file that is there. With `expected`, a file
// whose text is no longer that (someone else wrote it) is not touched.
SqlWrite writeSqlFile(const QString &path, const QString &text,
                      const std::optional<QString> &expected)
{
    SqlWrite out;
    QStringConverter::Encoding encoding = QStringConverter::Utf8;
    bool bom = false;
    bool crlf = false;
    QFile old(path);
    if (old.open(QIODevice::ReadOnly)) {
        const QByteArray bytes = old.read(EditorTabsModel::kMaxSqlFileBytes + 1);
        old.close();
        const auto found = QStringConverter::encodingForData(bytes);
        bom = found.has_value();
        QStringDecoder decoder(found.value_or(QStringConverter::Utf8));
        QString current = decoder.decode(bytes);
        if (!bom && decoder.hasError()) {
            encoding = QStringConverter::System;
            current = QString::fromLocal8Bit(bytes);
        } else if (found) {
            encoding = *found;
        }
        crlf = current.contains(QLatin1String("\r\n"));
        current.replace(QLatin1String("\r\n"), QLatin1String("\n"));
        if (expected && current != *expected && current != text) {
            out.conflict = true;
            return out;
        }
    }
    QString bytesText = text;
    if (crlf)
        bytesText.replace(QLatin1Char('\n'), QLatin1String("\r\n"));
    QStringEncoder encoder(
        encoding, bom ? QStringConverter::Flag::WriteBom : QStringConverter::Flag::Default);
    QByteArray bytes = encoder.encode(bytesText);
    if (encoder.hasError())
        bytes = bytesText.toUtf8(); // the old encoding cannot hold what was typed
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit()) {
        out.detail = path + QLatin1String(": ") + file.errorString();
        return out;
    }
    out.written = true;
    return out;
}
} // namespace

// ---- order, names and saving -------------------------------------------------------------------

void EditorTabsModel::moveTab(int from, int to)
{
    if (!valid(from) || !valid(to) || from == to)
        return;
    const QString current = idOf(m_current);
    if (!beginMoveRows({}, from, from, {}, to > from ? to + 1 : to))
        return;
    const auto begin = m_tabs.begin();
    if (from < to)
        std::rotate(begin + from, begin + from + 1, begin + to + 1);
    else
        std::rotate(begin + to, begin + from, begin + from + 1);
    m_current = rowOfId(current);
    endMoveRows();
    emit currentIndexChanged();
    renumber();
}

bool EditorTabsModel::isQuery(int row) const
{
    if (!valid(row))
        return false;
    const Tab &tab = m_tabs[static_cast<std::size_t>(row)];
    return !tab.table && !tab.structure && !tab.diagram && tab.migration.isEmpty();
}

void EditorTabsModel::renameTab(int row, const QString &title)
{
    const QString name = title.trimmed();
    if (!isQuery(row) || name.isEmpty() || name == titleOf(row))
        return;
    m_tabs[static_cast<std::size_t>(row)].data.title = name;
    emit dataChanged(index(row), index(row), { TitleRole, DisplayTitleRole });
    saveNow(row);
}

bool EditorTabsModel::isModified(int row) const
{
    if (!isQuery(row))
        return false;
    const EditorTab &tab = m_tabs[static_cast<std::size_t>(row)].data;
    return (!tab.filePath.isEmpty() || !tab.savedQueryId.isEmpty()) && tab.text != tab.savedText;
}

int EditorTabsModel::rowOfId(const QString &tabId) const
{
    for (int i = 0; i < count(); ++i)
        if (idOf(i) == tabId)
            return i;
    return -1;
}

void EditorTabsModel::markSaved(int row, const QString &text)
{
    m_tabs[static_cast<std::size_t>(row)].data.savedText = text;
    emit dataChanged(index(row), index(row), { ModifiedRole });
    saveNow(row);
}

QString EditorTabsModel::saveTab(int row, bool overwrite)
{
    if (!isQuery(row))
        return QStringLiteral("none");
    const EditorTab &tab = m_tabs[static_cast<std::size_t>(row)].data;
    if (!tab.filePath.isEmpty()) {
        writeFile(row, tab.filePath, !overwrite);
        return QStringLiteral("file");
    }
    if (!tab.savedQueryId.isEmpty()) {
        const QString text = tab.text;
        emit savedQuerySaveRequested(toId(tab.id), tab.savedQueryId, text);
        // The request may have unlinked the tab (the saved query is gone).
        if (m_tabs[static_cast<std::size_t>(row)].data.savedQueryId.isEmpty())
            return QStringLiteral("needsPath");
        markSaved(row, text);
        return QStringLiteral("library");
    }
    return QStringLiteral("needsPath");
}

void EditorTabsModel::saveTabAs(int row, const QUrl &file)
{
    const QString path = file.isLocalFile() ? file.toLocalFile() : file.toString();
    if (isQuery(row) && !path.isEmpty())
        writeFile(row, QFileInfo(path).absoluteFilePath(), false);
}

void EditorTabsModel::writeFile(int row, const QString &path, bool checkDisk)
{
    const EditorTab &tab = m_tabs[static_cast<std::size_t>(row)].data;
    const std::optional<QString> expected
        = checkDisk ? std::optional<QString>(tab.savedText) : std::nullopt;
    m_writer.start([self = QPointer<EditorTabsModel>(this), id = toId(tab.id), path,
                    text = tab.text, expected] {
        const SqlWrite result = writeSqlFile(path, text, expected);
        QMetaObject::invokeMethod(
            QCoreApplication::instance(),
            [self, id, path, text, result] {
                if (!self)
                    return;
                const QString name = QFileInfo(path).fileName();
                const int at = self->rowOfId(id);
                if (result.conflict) {
                    emit self->saveConflict(id, name);
                    return;
                }
                if (!result.written) {
                    emit self->failed(tr("“%1” could not be saved.").arg(name), result.detail);
                    return;
                }
                if (at >= 0) { // closed meanwhile: the file is written all the same
                    EditorTab &saved = self->m_tabs[static_cast<std::size_t>(at)].data;
                    if (saved.filePath != path) {
                        saved.filePath = path;
                        saved.savedQueryId.clear();
                        saved.title = name;
                        emit self->dataChanged(self->index(at), self->index(at),
                                               { TitleRole, DisplayTitleRole });
                    }
                    self->markSaved(at, text);
                }
                emit self->fileSaved(name);
            },
            Qt::QueuedConnection);
    });
}

void EditorTabsModel::linkSavedQuery(int row, const QString &savedQueryId)
{
    if (!isQuery(row) || savedQueryId.isEmpty())
        return;
    EditorTab &tab = m_tabs[static_cast<std::size_t>(row)].data;
    tab.savedQueryId = savedQueryId;
    tab.filePath.clear();
    markSaved(row, tab.text);
}

void EditorTabsModel::unlinkSavedQuery(const QString &tabId)
{
    const int row = rowOfId(tabId);
    if (row < 0)
        return;
    m_tabs[static_cast<std::size_t>(row)].data.savedQueryId.clear();
    emit dataChanged(index(row), index(row), { ModifiedRole });
    saveNow(row);
}

void EditorTabsModel::openSqlFiles(const QString &treeConnectionId, const QList<QUrl> &files)
{
    if (files.isEmpty())
        return;
    if (!m_loaded) {
        m_pendingFiles += files;
        m_pendingFilesConnection = treeConnectionId;
        return;
    }
    QThreadPool::globalInstance()->start([self = QPointer<EditorTabsModel>(this), treeConnectionId,
                                          files] {
        QList<SqlFile> read;
        for (const QUrl &url : files)
            read.append(readSqlFile(url));
        // Through the application: `self` is only looked at on its own thread.
        QMetaObject::invokeMethod(
            QCoreApplication::instance(),
            [self, treeConnectionId, read] {
                for (const SqlFile &file : read) {
                    if (!self)
                        return;
                    if (file.read) {
                        const int row = self->addQueryTab(treeConnectionId, file.text,
                                                          self->uniqueTitle(file.name));
                        self->m_tabs[static_cast<std::size_t>(row)].data.filePath = file.path;
                        self->markSaved(row, file.text);
                    } else
                        emit self->failed(
                            file.tooBig
                                ? tr("“%1” is larger than 10 MB and was not opened.").arg(file.name)
                                : tr("“%1” could not be read.").arg(file.name),
                            file.detail);
                }
            },
            Qt::QueuedConnection);
    });
}

int EditorTabsModel::addQueryTab(const QString &treeConnectionId, const QString &text,
                                 const QString &title)
{
    std::optional<QUuid> connection;
    if (!treeConnectionId.isEmpty()) {
        const QUuid id = QUuid::fromString(treeConnectionId);
        if (!id.isNull()
            && (!m_connections || m_connections->model()->indexOf(treeConnectionId) >= 0))
            connection = id;
    } else if (valid(m_current)) {
        connection = m_tabs[static_cast<std::size_t>(m_current)].data.connectionId;
    }

    Tab tab;
    tab.data.id = QUuid::createUuid();
    tab.data.connectionId = connection;
    tab.data.title = title;
    tab.data.text = text; // before the editor exists, so it opens with it
    tab.data.position = count();
    const int row = count();
    beginInsertRows({}, row, row);
    m_tabs.push_back(std::move(tab));
    endInsertRows();
    emit countChanged();
    saveNow(row);
    setCurrentIndex(row);
    return row;
}

int EditorTabsModel::openData(const QString &connectionId, const QStringList &parts,
                              const QString &kind)
{
    const QUuid connection = QUuid::fromString(connectionId);
    const auto objectKind = kindFromName(kind);
    if (!objectKind || connection.isNull() || parts.isEmpty()
        || (m_connections && m_connections->model()->indexOf(connectionId) < 0))
        return -1;
    if (const int open = dataRowOf(connectionId, parts, kind); open >= 0) {
        setCurrentIndex(open);
        return open;
    }

    Tab tab;
    tab.data.id = QUuid::createUuid();
    tab.data.connectionId = connection;
    tab.data.title = parts.last();
    tab.data.kind = QStringLiteral("data");
    tab.data.objectKind = kind;
    tab.data.objectParts = parts;
    tab.data.position = count();
    tab.table = ObjectPath { parts, *objectKind };
    const int row = count();
    beginInsertRows({}, row, row);
    m_tabs.push_back(std::move(tab));
    endInsertRows();
    emit countChanged();
    saveNow(row);
    setCurrentIndex(row);
    emit dataRequested(idOf(row));
    return row;
}

int EditorTabsModel::dataRowOf(const QString &connectionId, const QStringList &parts,
                               const QString &kind) const
{
    const QUuid connection = QUuid::fromString(connectionId);
    const auto objectKind = kindFromName(kind);
    if (!objectKind || connection.isNull())
        return -1;
    for (int i = 0; i < count(); ++i) {
        const Tab &t = m_tabs[static_cast<std::size_t>(i)];
        if (t.table && t.data.connectionId == connection && t.table->parts == parts
            && t.table->kind == *objectKind)
            return i;
    }
    return -1;
}

bool EditorTabsModel::isData(int row) const
{
    return valid(row) && m_tabs[static_cast<std::size_t>(row)].table.has_value();
}

int EditorTabsModel::openStructure(const QString &connectionId, const QStringList &parts,
                                   const QString &kind)
{
    const QUuid connection = QUuid::fromString(connectionId);
    const auto objectKind = structureKindFromName(kind);
    if (!objectKind || connection.isNull() || parts.isEmpty()
        || (m_connections && m_connections->model()->indexOf(connectionId) < 0))
        return -1;
    for (int i = 0; i < count(); ++i) {
        const Tab &t = m_tabs[static_cast<std::size_t>(i)];
        if (t.structure && t.data.connectionId == connection && t.structure->parts == parts
            && t.structure->kind == *objectKind) {
            setCurrentIndex(i);
            return i;
        }
    }
    Tab tab;
    tab.data.id = QUuid::createUuid();
    tab.data.connectionId = connection;
    tab.data.title = parts.last();
    tab.data.kind = QStringLiteral("structure");
    tab.data.objectKind = kind;
    tab.data.objectParts = parts;
    tab.data.position = count();
    tab.structure = ObjectPath { parts, *objectKind };
    const int row = count();
    beginInsertRows({}, row, row);
    m_tabs.push_back(std::move(tab));
    endInsertRows();
    emit countChanged();
    saveNow(row);
    setCurrentIndex(row);
    return row;
}

bool EditorTabsModel::isStructure(int row) const
{
    return valid(row) && m_tabs[static_cast<std::size_t>(row)].structure.has_value();
}

std::optional<ObjectPath> EditorTabsModel::structureOf(int row) const
{
    return valid(row) ? m_tabs[static_cast<std::size_t>(row)].structure : std::nullopt;
}

int EditorTabsModel::openDiagram(const QString &connectionId, const QStringList &scopeParts)
{
    const QUuid connection = QUuid::fromString(connectionId);
    if (connection.isNull() || scopeParts.isEmpty() || scopeParts.size() > 2
        || (m_connections && m_connections->model()->indexOf(connectionId) < 0))
        return -1;
    for (int i = 0; i < count(); ++i) {
        const Tab &t = m_tabs[static_cast<std::size_t>(i)];
        if (t.diagram && t.data.connectionId == connection && t.diagram->parts == scopeParts) {
            setCurrentIndex(i);
            return i;
        }
    }
    Tab tab;
    tab.data.id = QUuid::createUuid();
    tab.data.connectionId = connection;
    tab.data.title = tr("Diagram: %1").arg(scopeParts.last());
    tab.data.kind = QStringLiteral("diagram");
    tab.data.objectKind = QStringLiteral("schema");
    tab.data.objectParts = scopeParts;
    tab.data.position = count();
    tab.diagram = scopeOf(scopeParts);
    const int row = count();
    beginInsertRows({}, row, row);
    m_tabs.push_back(std::move(tab));
    endInsertRows();
    emit countChanged();
    saveNow(row);
    setCurrentIndex(row);
    return row;
}

bool EditorTabsModel::isDiagram(int row) const
{
    return valid(row) && m_tabs[static_cast<std::size_t>(row)].diagram.has_value();
}

std::optional<ObjectPath> EditorTabsModel::diagramOf(int row) const
{
    return valid(row) ? m_tabs[static_cast<std::size_t>(row)].diagram : std::nullopt;
}

QStringList EditorTabsModel::objectPartsOf(int row) const
{
    const auto object = isData(row) ? tableOf(row) : structureOf(row);
    return object ? object->parts : QStringList();
}

QString EditorTabsModel::objectKindOf(int row) const
{
    return isData(row) || isStructure(row) ? m_tabs[static_cast<std::size_t>(row)].data.objectKind
                                           : QString();
}

int EditorTabsModel::openMigration(const QString &connectionId, const QString &database,
                                   const QString &name)
{
    const QUuid connection = QUuid::fromString(connectionId);
    if (connection.isNull() || name.isEmpty()
        || (m_connections && m_connections->model()->indexOf(connectionId) < 0))
        return -1;
    for (int i = 0; i < count(); ++i) {
        const Tab &t = m_tabs[static_cast<std::size_t>(i)];
        if (t.migration == name && t.data.connectionId == connection
            && t.migrationDatabase == database) {
            setCurrentIndex(i);
            return i;
        }
    }
    Tab tab;
    tab.data.id = QUuid::createUuid();
    tab.data.connectionId = connection;
    tab.data.title = name;
    tab.migration = name;
    tab.migrationDatabase = database;
    const int row = count();
    beginInsertRows({}, row, row);
    m_tabs.push_back(std::move(tab));
    endInsertRows();
    emit countChanged();
    setCurrentIndex(row);
    return row;
}

bool EditorTabsModel::isMigration(int row) const
{
    return valid(row) && !m_tabs[static_cast<std::size_t>(row)].migration.isEmpty();
}

QString EditorTabsModel::migrationOf(int row) const
{
    return valid(row) ? m_tabs[static_cast<std::size_t>(row)].migration : QString();
}

QString EditorTabsModel::migrationDatabaseOf(int row) const
{
    return valid(row) ? m_tabs[static_cast<std::size_t>(row)].migrationDatabase : QString();
}

std::optional<ObjectPath> EditorTabsModel::tableOf(int row) const
{
    return valid(row) ? m_tabs[static_cast<std::size_t>(row)].table : std::nullopt;
}

void EditorTabsModel::closeTab(int row)
{
    if (!valid(row))
        return;
    const QUuid id = m_tabs[static_cast<std::size_t>(row)].data.id;
    const bool stored = m_tabs[static_cast<std::size_t>(row)].stored();
    beginRemoveRows({}, row, row);
    m_tabs.erase(m_tabs.begin() + row);
    endRemoveRows();
    if (stored) {
        ensureStore();
        m_store->remove(id);
    }
    emit countChanged();
    if (row < m_current)
        --m_current;
    else if (row == m_current)
        m_current = std::min(row, count() - 1);
    emit currentIndexChanged();
    renumber();
    storeCurrent();
    requestPendingData();
}

bool EditorTabsModel::hasText(int row) const
{
    return valid(row) && !m_tabs[static_cast<std::size_t>(row)].data.text.trimmed().isEmpty();
}

void EditorTabsModel::setCurrentIndex(int index)
{
    if (index == m_current || (index < 0 && count() > 0) || index >= count())
        return;
    m_current = index;
    emit currentIndexChanged();
    storeCurrent();
    requestPendingData();
}

// Remembers the current tab for the next start. Nothing is written before the stored tabs are
// loaded (the order of the store's queue would put it ahead of tabs not yet seen), and a tab that
// is not stored leaves the mark where it was.
void EditorTabsModel::storeCurrent()
{
    if (!m_loaded || !valid(m_current) || !m_tabs[static_cast<std::size_t>(m_current)].stored())
        return;
    ensureStore();
    m_store->setCurrent(m_tabs[static_cast<std::size_t>(m_current)].data.id);
}

void EditorTabsModel::cycle(int step)
{
    if (count() > 1)
        setCurrentIndex(((m_current + step) % count() + count()) % count());
}

QString EditorTabsModel::idOf(int row) const
{
    return valid(row) ? toId(m_tabs[static_cast<std::size_t>(row)].data.id) : QString();
}

QString EditorTabsModel::titleOf(int row) const
{
    return valid(row) ? m_tabs[static_cast<std::size_t>(row)].data.title : QString();
}

QString EditorTabsModel::connectionIdOf(int row) const
{
    if (!valid(row))
        return {};
    const auto &c = m_tabs[static_cast<std::size_t>(row)].data.connectionId;
    return c ? toId(*c) : QString();
}

QString EditorTabsModel::textOf(int row) const
{
    return valid(row) ? m_tabs[static_cast<std::size_t>(row)].data.text : QString();
}

int EditorTabsModel::cursorOf(int row) const
{
    return valid(row) ? m_tabs[static_cast<std::size_t>(row)].data.cursorPosition : 0;
}

void EditorTabsModel::setText(int row, const QString &text)
{
    if (!valid(row))
        return;
    Tab &tab = m_tabs[static_cast<std::size_t>(row)];
    if (tab.data.text == text)
        return;
    const bool modified = isModified(row);
    tab.data.text = text;
    tab.stale = true;
    m_splitTimer.start();
    markDirty(row);
    if (isModified(row) != modified)
        emit dataChanged(index(row), index(row), { ModifiedRole });
}

void EditorTabsModel::setCursor(int row, int position)
{
    if (!valid(row))
        return;
    Tab &tab = m_tabs[static_cast<std::size_t>(row)];
    if (tab.data.cursorPosition == position)
        return;
    tab.data.cursorPosition = position;
    markDirty(row);
}

void EditorTabsModel::setConnection(int row, const QString &connectionId)
{
    if (!valid(row))
        return;
    Tab &tab = m_tabs[static_cast<std::size_t>(row)];
    std::optional<QUuid> connection;
    if (!connectionId.isEmpty()) {
        const QUuid id = QUuid::fromString(connectionId);
        if (!id.isNull())
            connection = id;
    }
    if (tab.data.connectionId == connection)
        return;
    tab.data.connectionId = connection;
    tab.data.database.clear(); // it named a database of the previous one
    tab.computed = false;
    emit dataChanged(index(row), index(row),
                     { ConnectionIdRole, DatabaseRole, ConnectionNameRole, ColorIndexRole,
                       ProductionRole, DefinitionRole });
    emit statementsChanged(row);
    saveNow(row);
}

QString EditorTabsModel::databaseOf(int row) const
{
    return valid(row) ? m_tabs[static_cast<std::size_t>(row)].data.database : QString();
}

void EditorTabsModel::setDatabase(int row, const QString &database)
{
    if (!valid(row))
        return;
    Tab &tab = m_tabs[static_cast<std::size_t>(row)];
    if (tab.data.database == database)
        return;
    tab.data.database = database;
    emit dataChanged(index(row), index(row), { DatabaseRole });
    saveNow(row);
}

// ---- statements --------------------------------------------------------------------------------

const ISqlDialect *EditorTabsModel::dialectOf(const Tab &tab, QString *error) const
{
    if (!tab.data.connectionId || !m_connections)
        return nullptr;
    const auto profile = m_connections->model()->profile(*tab.data.connectionId);
    if (!profile)
        return nullptr;
    // Not loaded yet: no dialect now; the plugin loads in the background.
    IDatabaseProvider *provider = m_connections->providerNow(profile->providerId);
    if (provider == nullptr && error != nullptr)
        *error = tr("The database engine is not ready yet. Try again in a moment.");
    return provider ? &provider->dialect() : nullptr;
}

QString EditorTabsModel::definitionOf(int row) const
{
    if (!valid(row))
        return QStringLiteral("SQL");
    const Tab &tab = m_tabs[static_cast<std::size_t>(row)];
    if (!tab.data.connectionId || !m_connections)
        return QStringLiteral("SQL");
    const auto profile = m_connections->model()->profile(*tab.data.connectionId);
    if (!profile)
        return QStringLiteral("SQL");
    const auto cached = m_definitions.constFind(profile->providerId);
    if (cached != m_definitions.constEnd())
        return cached.value();
    const ISqlDialect *dialect = dialectOf(tab);
    if (!dialect)
        return QStringLiteral("SQL");
    return m_definitions.insert(profile->providerId, dialect->highlightingDefinition()).value();
}

void EditorTabsModel::split(Tab &tab)
{
    tab.statements.clear();
    tab.computed = true;
    tab.stale = false;
    const ISqlDialect *dialect = dialectOf(tab);
    if (!dialect)
        return;
    const QStringView text = tab.data.text;
    qsizetype scanned = 0;
    int line = 1;
    // Positions come in ascending order, so the lines are counted in one pass over the text.
    const auto lineAt = [&](qsizetype pos) {
        pos = std::clamp<qsizetype>(pos, scanned, text.size());
        line += static_cast<int>(text.mid(scanned, pos - scanned).count(QLatin1Char('\n')));
        scanned = pos;
        return line;
    };
    for (const StatementRange &r : dialect->splitStatements(text)) {
        Statement s;
        s.begin = r.begin;
        s.end = r.end;
        s.startLine = lineAt(r.begin);
        s.endLine = lineAt(r.end);
        tab.statements.push_back(s);
    }
}

QVariantMap EditorTabsModel::rangeMap(const Statement &s) const
{
    return { { QStringLiteral("begin"), static_cast<int>(s.begin) },
             { QStringLiteral("end"), static_cast<int>(s.end) },
             { QStringLiteral("startLine"), s.startLine },
             { QStringLiteral("endLine"), s.endLine } };
}

QVariantMap EditorTabsModel::statementAt(int row, int position)
{
    QVariantMap out { { QStringLiteral("index"), -1 }, { QStringLiteral("count"), 0 } };
    if (!valid(row))
        return out;
    Tab &tab = m_tabs[static_cast<std::size_t>(row)];
    if (!tab.computed)
        split(tab);
    const auto &all = tab.statements;
    if (all.empty())
        return out;
    // Inside a statement (its end included); else after the last one that ended before the
    // cursor; else before the first.
    int pick = -1;
    for (std::size_t i = 0; i < all.size(); ++i) {
        if (position >= all[i].begin && position <= all[i].end) {
            pick = static_cast<int>(i);
            break;
        }
        if (all[i].end < position)
            pick = static_cast<int>(i);
    }
    if (pick < 0)
        pick = 0;
    out = rangeMap(all[static_cast<std::size_t>(pick)]);
    out.insert(QStringLiteral("index"), pick);
    out.insert(QStringLiteral("count"), static_cast<int>(all.size()));
    return out;
}

QVariantMap EditorTabsModel::statementNow(int row, int position)
{
    if (valid(row) && m_tabs[static_cast<std::size_t>(row)].stale) {
        split(m_tabs[static_cast<std::size_t>(row)]);
        emit statementsChanged(row);
    }
    return statementAt(row, position);
}

QVariantMap EditorTabsModel::run(int row, bool all, int position, bool append)
{
    return plan(row, all, position, -1, -1, append);
}

QVariantMap EditorTabsModel::runSelection(int row, int position, int begin, int end)
{
    return plan(row, true, position, begin, end);
}

QVariantMap EditorTabsModel::plan(int row, bool all, int position, int selectionBegin,
                                  int selectionEnd, bool append)
{
    QVariantMap plan { { QStringLiteral("ok"), false },
                       { QStringLiteral("kind"), QStringLiteral("none") },
                       { QStringLiteral("ranges"), QVariantList() } };
    const auto say = [&plan](const QString &message) {
        plan.insert(QStringLiteral("message"), message);
        return plan;
    };
    if (!valid(row))
        return say(tr("No query is open."));
    Tab &tab = m_tabs[static_cast<std::size_t>(row)];
    plan.insert(QStringLiteral("tabId"), toId(tab.data.id));
    if (tab.table)
        return say(tr("A data tab shows a table; it runs no SQL."));
    if (tab.structure)
        return say(tr("A structure tab shows a table's definition; it runs no SQL."));
    if (tab.diagram)
        return say(tr("A diagram tab shows the tables of a schema; it runs no SQL."));
    if (!tab.migration.isEmpty())
        return say(tr("A migration tab shows code; it runs no SQL."));
    if (!tab.data.connectionId)
        return say(tr("Choose a connection first."));
    plan.insert(QStringLiteral("connectionId"), toId(*tab.data.connectionId));
    if (!dialectOf(tab))
        return say(tr("The database engine could not be loaded."));

    split(tab);
    emit statementsChanged(row);
    if (tab.statements.empty())
        return say(tr("Nothing to run."));

    QVariantList ranges;
    QString message;
    if (all && selectionEnd > selectionBegin && selectionBegin >= 0) {
        // Only what the selection touches: the statements that overlap it, whole.
        for (const Statement &s : tab.statements) {
            if (s.begin < selectionEnd && s.end > selectionBegin)
                ranges.append(rangeMap(s));
        }
        if (ranges.isEmpty())
            return say(tr("The selection has no statement to run."));
        const int n = static_cast<int>(ranges.size());
        message = n == 1 ? tr("1 statement in the selection")
                         : tr("%1 statements in the selection").arg(n);
        plan.insert(QStringLiteral("kind"), QStringLiteral("selection"));
        plan.insert(QStringLiteral("count"), n);
    } else if (all) {
        for (const Statement &s : tab.statements)
            ranges.append(rangeMap(s));
        const int n = static_cast<int>(tab.statements.size());
        message = n == 1 ? tr("1 statement") : tr("%1 statements").arg(n);
        plan.insert(QStringLiteral("kind"), QStringLiteral("all"));
        plan.insert(QStringLiteral("count"), n);
    } else {
        const QVariantMap one = statementAt(row, position);
        ranges.append(one);
        const int startLine = one.value(QStringLiteral("startLine")).toInt();
        const int endLine = one.value(QStringLiteral("endLine")).toInt();
        const QString head = tr("Statement %1 of %2")
                                 .arg(one.value(QStringLiteral("index")).toInt() + 1)
                                 .arg(one.value(QStringLiteral("count")).toInt());
        message = startLine == endLine
            ? tr("%1, line %2").arg(head).arg(startLine)
            : tr("%1, lines %2–%3").arg(head).arg(startLine).arg(endLine);
        plan.insert(QStringLiteral("kind"), QStringLiteral("statement"));
        plan.insert(QStringLiteral("index"), one.value(QStringLiteral("index")));
        plan.insert(QStringLiteral("count"), one.value(QStringLiteral("count")));
    }
    plan.insert(QStringLiteral("ok"), true);
    plan.insert(QStringLiteral("ranges"), ranges);
    plan.insert(QStringLiteral("message"), message);
    plan.insert(QStringLiteral("append"), append);
    emit runRequested(plan);
    return plan;
}

} // namespace quarry::ui
