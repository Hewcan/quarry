#pragma once

#include <quarry/mods/mod_host.h>

#include <QAbstractListModel>
#include <QPointer>
#include <QtQml/qqmlregistration.h>

#include <deque>

namespace quarry::ui {

// The log lines of the mods (ModHost::logs), oldest first, filtered by mod and by level. It is what
// the mods console shows: time, mod, level in words and the text. New lines arrive with
// ModHost::logged; clearing arrives with logsCleared.
class ModLogModel : public QAbstractListModel
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Owned by ModController")

    // "" = every mod.
    Q_PROPERTY(QString modFilter READ modFilter WRITE setModFilter NOTIFY filterChanged FINAL)
    // The lowest level shown: 0 Info (everything), 1 Warning and Error, 2 Error only.
    Q_PROPERTY(int minLevel READ minLevel WRITE setMinLevel NOTIFY filterChanged FINAL)
    Q_PROPERTY(int count READ count NOTIFY countChanged FINAL)

public:
    enum Role {
        TimeRole = Qt::UserRole + 1, // "14:03:22"
        ModIdRole,
        ModNameRole,
        LevelRole, // 0 Info, 1 Warning, 2 Error
        LevelTextRole, // "Info", "Warning", "Error" (translated)
        TextRole,
        LineRole, // the whole line as one text, for the screen reader and for Copy
    };

    explicit ModLogModel(QObject *parent = nullptr);

    // Not owned. Loads what the host holds.
    void setHost(quarry::mods::ModHost *host);
    void reload();

    QString modFilter() const { return m_modFilter; }
    void setModFilter(const QString &modId);
    int minLevel() const { return m_minLevel; }
    void setMinLevel(int level);
    int count() const { return static_cast<int>(m_rows.size()); }

    // The lines shown, one per line of text: what the Copy button puts on the clipboard.
    Q_INVOKABLE QString filteredText() const;

    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

signals:
    void filterChanged();
    void countChanged();

private:
    struct Line
    {
        quint64 seq = 0;
        quarry::mods::ModLogEntry entry;
    };

    bool passes(const quarry::mods::ModLogEntry &entry) const;
    QString lineText(const Line &line) const;
    QString nameOf(const QString &modId) const;
    void append(const quarry::mods::ModLogEntry &entry);
    void onCleared(const QString &modId);
    void rebuildRows();

    QPointer<quarry::mods::ModHost> m_host;
    std::deque<Line> m_all; // every line, any filter
    std::deque<Line> m_rows; // the ones that pass the filter
    quint64 m_seq = 0;
    QString m_modFilter;
    int m_minLevel = 0;
};

} // namespace quarry::ui
