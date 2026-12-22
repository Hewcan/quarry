#pragma once

#include <QObject>
#include <QString>
#include <QStringList>

class QLocalServer;

namespace quarry::ui {

// Hands the files of a second launch to the Quarry already running for this user, so that two
// processes do not end up writing the tabs of one quarry.db.
class SingleInstance : public QObject
{
    Q_OBJECT

public:
    using QObject::QObject;

    // The same for every launch of one user.
    static QString defaultName();
    // Blocking, for start-up only. True when a running instance took `files` ({} only asks
    // whether there is one).
    static bool send(const QString &name, const QStringList &files);
    // shortcut: two launches in the same instant can both listen, a QLockFile would close that.
    bool listen(const QString &name);

signals:
    void received(const QStringList &files);

private:
    QLocalServer *m_server = nullptr;
};

} // namespace quarry::ui
