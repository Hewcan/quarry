#pragma once

#include "er_diagram.h"

#include <quarry/object_path.h>
#include <quarry/provider_api.h>
#include <quarry/result.h>
#include <quarry/session.h>

#include <QHash>
#include <QImage>
#include <QList>
#include <QMetaObject>
#include <QObject>
#include <QSet>
#include <QString>
#include <QTimer>
#include <QUrl>
#include <QVariantMap>
#include <QtQml/qqmlregistration.h>

#include <functional>
#include <map>

namespace quarry::ui {

class ConnectionController;
class EditorTabsModel;

// The data of the ER diagram tabs (H29, ROADMAP). For each tab it lists the tables of the scope (a
// database or a schema, found with Session::children, looking inside the folders of the tree),
// describes each with Session::describe on the tree's metadata session, and builds an ErDiagram
// from the columns and foreign keys. No change in the provider ABI. Asynchronous and cached per
// tab; reload() reads again. A failure is the tab's state ("Try again"), not a dialog.
//
// Declare it after the ConnectionController, like StructureController.
class ErDiagramController : public QObject
{
    Q_OBJECT
    QML_ELEMENT

    Q_PROPERTY(quarry::ui::ConnectionController *connections READ connections WRITE setConnections
                   NOTIFY connectionsChanged FINAL)
    Q_PROPERTY(quarry::ui::EditorTabsModel *tabs READ tabs WRITE setTabs NOTIFY tabsChanged FINAL)

public:
    static constexpr int kWaitMs = 30000;
    static constexpr int kPollMs = 250;
    // describe() requests in flight per diagram: the metadata session is shared with the tree.
    static constexpr int kMaxDescribing = 8;

    explicit ErDiagramController(QObject *parent = nullptr);
    ~ErDiagramController() override;

    ConnectionController *connections() const { return m_connections; }
    void setConnections(ConnectionController *connections);
    EditorTabsModel *tabs() const { return m_tabs; }
    void setTabs(EditorTabsModel *tabs);

    // Reads the tables of the tab unless they are read or being read.
    Q_INVOKABLE void load(const QString &tabId);
    Q_INVOKABLE void reload(const QString &tabId);
    // {state ("idle" | "loading" | "ready" | "failed"), message, detail, scope (name), tableCount,
    //  relationCount, progress ("3 of 12"), width, height, tables: ErDiagram::tableList(),
    //  relations: ErDiagram::relationList(), edges: ErDiagram::edgeList()}.
    Q_INVOKABLE QVariantMap infoOf(const QString &tabId) const;
    // The diagram as SVG text ("" until it is ready).
    Q_INVOKABLE QString svgOf(const QString &tabId) const;
    // Writes the SVG of the tab to `path` (a local path or a file: URL) off the UI thread.
    // {started, message}; the end is exported().
    Q_INVOKABLE QVariantMap exportSvg(const QString &tabId, const QString &path);
    // Writes the PNG the view grabbed (a QImage) to `path` off the UI thread; same result as
    // exportSvg. A null image (the sheet is over the GPU texture limit) is a plain message.
    Q_INVOKABLE QVariantMap exportPng(const QString &tabId, const QString &path,
                                      const QImage &image);
    // "<last export folder>/<scope>.<ext>" as a file: URL, the name the save dialog proposes.
    Q_INVOKABLE QUrl defaultUrl(const QString &tabId, const QString &extension) const;
    // A local path from a file: URL or a plain path.
    Q_INVOKABLE QString localPath(const QString &urlOrPath) const;
    // Drops what is cached for tabs that are gone.
    void prune();

signals:
    void connectionsChanged();
    void tabsChanged();
    void changed(const QString &tabId);
    void announcement(const QString &text, bool assertive);
    // End of an export (SVG here, PNG from the view); `message` is empty when the file was written.
    void exported(const QString &tabId, const QString &path, const QString &message);

private:
    enum class State { Idle, Loading, Ready, Failed };
    struct Entry
    {
        ObjectPath scope;
        QString connectionId;
        QString scopeName;
        const Session *session = nullptr;
        State state = State::Idle;
        Error error;
        qint64 waitedMs = 0;
        QSet<quint64> listing; // children() requests in flight
        QHash<quint64, QString> describing; // describe() request -> table key
        QList<ObjectPath> queued; // tables still to describe
        QList<QString> order; // table keys in tree order (the full path, so equal names differ)
        QHash<QString, ObjectPath> paths;
        QHash<QString, TableDetails> details;
        QList<QString> skipped; // tables whose describe() failed; the rest is still drawn
        Error firstError;
        int total = 0;
        int done = 0;
        ErDiagram diagram;
    };

    void writeAsync(const QString &tabId, const QString &local, std::function<QString()> write);
    void start(const QString &tabId, Entry &e);
    bool askNow(const QString &tabId, Entry &e);
    void fail(const QString &tabId, Entry &e, const Error &error);
    void finish(const QString &tabId, Entry &e);
    void retryWaiting();
    void watch(Session *session);
    void onSessionGone(const Session *session);
    void onChildren(const Session *session, quint64 id, const std::vector<SchemaNode> &nodes);
    void onChildrenFailed(const Session *session, quint64 id, const Error &error);
    void onDescribed(const Session *session, quint64 id, const TableDetails &details);
    void onDescribeFailed(const Session *session, quint64 id, const Error &error);
    Entry *entryOf(const Session *session, quint64 id, QString *tabId);
    void maybeFinish(const QString &tabId, Entry &e);
    void pump(Entry &e);
    void skip(const QString &tabId, Entry &e, quint64 id, const Error &error);

    ConnectionController *m_connections = nullptr;
    EditorTabsModel *m_tabs = nullptr;
    QList<QMetaObject::Connection> m_links;
    std::map<QString, Entry> m_entries;
    QSet<const Session *> m_watched;
    QTimer m_poll;
};

} // namespace quarry::ui
