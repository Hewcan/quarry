#pragma once

#include <QAbstractListModel>
#include <QPointer>
#include <QtQml/qqmlregistration.h>

namespace quarry::mods {
class ModHost;
}

namespace quarry::ui {

// The mods the host discovered, for the console's list: name, id, version, state in words and, for
// a disabled mod, why. ModController owns it and calls reload() after each discovery; a state
// change of one mod only touches its row.
class ModListModel : public QAbstractListModel
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Owned by ModController")

    Q_PROPERTY(int count READ count NOTIFY countChanged FINAL)

public:
    enum Role {
        ModIdRole = Qt::UserRole + 1,
        NameRole,
        VersionRole,
        DescriptionRole,
        StateRole, // "inactive" | "active" | "disabled"
        StateTextRole, // the same in words, translated
        ReasonRole, // why a disabled mod stopped; "" otherwise
        PermissionsRole, // plain-language descriptions
        ActiveRole,
    };

    explicit ModListModel(QObject *parent = nullptr);

    // Not owned; it outlives the model (both are children of ModController).
    void setHost(quarry::mods::ModHost *host);
    // Reads the host's mods again (after discover()).
    void reload();

    int count() const { return static_cast<int>(m_ids.size()); }
    Q_INVOKABLE QString idAt(int row) const;
    Q_INVOKABLE QString nameOf(const QString &modId) const;
    Q_INVOKABLE int indexOf(const QString &modId) const;

    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

signals:
    void countChanged();

private:
    void onStateChanged(const QString &modId);

    QPointer<quarry::mods::ModHost> m_host;
    QStringList m_ids; // sorted by name, then id
};

} // namespace quarry::ui
