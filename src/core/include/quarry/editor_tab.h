#pragma once

#include <QDateTime>
#include <QList>
#include <QMetaType>
#include <QString>
#include <QStringList>
#include <QUuid>

#include <optional>

namespace quarry {

// An open SQL editor tab, persisted in quarry.db so typed text is never lost.
struct EditorTab
{
    QUuid id; // null = new; EditorTabStore generates one on first save
    std::optional<QUuid> connectionId; // nullopt = tab without a connection
    QString title; // "Query 1"...; non-empty
    QString text;
    int cursorPosition = 0;
    int position = 0; // order in the tab bar
    QDateTime updatedAt; // UTC, set by EditorTabStore
    // "query" (text), or "data" / "structure": a reference to a table, view or materialized view.
    // Those two keep no text; objectKind is "table" | "view" | "materializedView", and for a
    // structure tab also "sequence" | "function" | "procedure" | "trigger".
    QString kind = QStringLiteral("query");
    QString objectKind;
    QStringList objectParts;
    bool current = false; // the tab that was active (set by EditorTabStore::setCurrent)
    QString database; // the database the tab runs against; "" = the connection's own
    // Where Save writes a query tab: a .sql file or a saved query. Both empty = neither yet.
    QString filePath;
    QString savedQueryId;
    QString savedText; // the text as last read from or written to that place
};

} // namespace quarry

Q_DECLARE_METATYPE(quarry::EditorTab)
Q_DECLARE_METATYPE(QList<quarry::EditorTab>)
