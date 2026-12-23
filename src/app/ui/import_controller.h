#pragma once

#include "connection_controller.h"

#include <quarry/credential_store.h>
#include <quarry/dbeaver_import.h>

#include <QList>
#include <QObject>
#include <QString>
#include <QThreadPool>
#include <QVariantList>
#include <QtQml/qqmlregistration.h>

#include <functional>

namespace quarry::ui {

// "Import connections…": reads another client's connections (DBeaver) off the UI thread, lists
// them and saves the chosen ones one by one, the secrets to the system keychain first. A secret
// the keychain refuses is not kept anywhere else: that connection asks for it when connecting.
class ImportController : public QObject
{
    Q_OBJECT
    QML_ELEMENT

    Q_PROPERTY(quarry::ui::ConnectionController *connections READ connections WRITE setConnections
                   NOTIFY connectionsChanged FINAL)
    // [{name, engine, summary, production, supported, exists, hasPassword}]. No secrets.
    Q_PROPERTY(QVariantList rows READ rows NOTIFY rowsChanged FINAL)
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged FINAL)
    // Why the file could not be read ("" = it could).
    Q_PROPERTY(QString errorMessage READ errorMessage NOTIFY rowsChanged FINAL)
    Q_PROPERTY(bool passwordsUnreadable READ passwordsUnreadable NOTIFY rowsChanged FINAL)

public:
    using WriteSecret = std::function<void(QUuid, SecretKind, QString)>;

    explicit ImportController(QObject *parent = nullptr);
    // No destructor: m_pool joins the reader before the rest goes.

    ConnectionController *connections() const { return m_connections; }
    void setConnections(ConnectionController *connections);
    QVariantList rows() const { return m_rows; }
    bool busy() const { return m_busy; }
    QString errorMessage() const { return m_error; }
    bool passwordsUnreadable() const { return m_passwordsUnreadable; }

    Q_INVOKABLE static QString defaultPath();
    Q_INVOKABLE void load(const QString &path);
    // `indexes` into rows. imported() answers when all of them are handed to the store.
    Q_INVOKABLE void importRows(const QVariantList &indexes);

    // Tests replace the keychain; the answers go to secretWritten() / secretRefused().
    void setSecretWriter(WriteSecret writer) { m_write = std::move(writer); }
    void secretWritten(QUuid id, SecretKind kind);
    void secretRefused(QUuid id, SecretKind kind);

signals:
    void connectionsChanged();
    void rowsChanged();
    void busyChanged();
    // `askLater`: how many of them will ask for a password the keychain did not take.
    void imported(int count, int askLater);

private:
    void onLoaded(Result<DBeaverImport> &&result);
    bool exists(const ConnectionProfile &profile) const;
    void next();
    void writeNext();
    void setBusy(bool busy);

    ConnectionController *m_connections = nullptr;
    CredentialStore m_credentials;
    WriteSecret m_write;
    QList<ImportedConnection> m_found;
    QList<ImportedConnection> m_queue;
    ImportedConnection m_current;
    QVariantList m_rows;
    QString m_error;
    bool m_passwordsUnreadable = false;
    bool m_busy = false;
    bool m_waiting = false; // a secret of m_current is being written
    SecretKind m_waitingKind = SecretKind::Password;
    bool m_lost = false; // the keychain refused a secret of m_current
    int m_imported = 0;
    int m_askLater = 0;
    QThreadPool m_pool; // last member: it joins before the rest goes
};

} // namespace quarry::ui
