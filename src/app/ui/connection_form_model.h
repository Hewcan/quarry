#pragma once

#include <quarry/provider_api.h>
#include <quarry/ssh_tunnel_config.h>

#include <QAbstractListModel>
#include <QStringList>
#include <QVariantMap>
#include <QtQml/qqmlregistration.h>

#include <vector>

namespace quarry::ui {

// Where the "save in the keychain / ask every time" choice of the SSH secret lives in
// ConnectionProfile::values: "keychain" (default) or "ask". The tunnel ignores it; it is not a
// secret.
inline constexpr const char *kSshSecretModeKey = "ssh.secretMode";
// How the server is written, also in ConnectionProfile::values and ignored by the engines: "url"
// (missing = by host), and the URL parameters that no field holds, as they were written.
inline constexpr const char *kConnectByKey = "ui.connectBy";
inline constexpr const char *kUrlParamsKey = "ui.urlParams";

// The fields of one engine's connection form (ConnectionField list of the provider), edited by
// the dialog. Secret fields are not rows: they are the single password control of the dialog and
// only their keys are kept (secretKeys()), to hand to ConnectionStore::save(). The SSH tunnel
// section is not made of rows either: it is a fixed set of properties, shown only when the engine
// has Capability::Ssh, and stored in values() under the SshTunnelConfig keys.
class ConnectionFormModel : public QAbstractListModel
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Owned by ConnectionController")

    Q_PROPERTY(bool hasAdvanced READ hasAdvanced NOTIFY fieldsChanged FINAL)
    Q_PROPERTY(bool hasSecret READ hasSecret NOTIFY fieldsChanged FINAL)
    // No row has an error. Rows are checked live: the dialog decides when to show the message.
    Q_PROPERTY(bool valid READ isValid NOTIFY validChanged FINAL)
    // True once any engine or SSH field has been edited since the last setFields()/setValues().
    Q_PROPERTY(bool dirty READ isDirty NOTIFY dirtyChanged FINAL)
    // The engine has a "database" field and it is blank: the connection spans the server's
    // databases (the dialog then leaves the migrations of each database to the tree).
    Q_PROPERTY(bool databaseBlank READ databaseBlank NOTIFY validChanged FINAL)

    // "Connect by": the engines with a server and a port can also be given as a URL. By host, `url`
    // is a preview of the fields; by URL it is what the user writes and it decides the server, the
    // port and the database, whose rows are then read-only. The user, the password and the
    // parameters that have a field move to it (commitUrl()), so the URL never keeps a password.
    Q_PROPERTY(bool urlAvailable READ urlAvailable NOTIFY urlChanged FINAL)
    Q_PROPERTY(bool byUrl READ byUrl WRITE setByUrl NOTIFY urlChanged FINAL)
    Q_PROPERTY(QString url READ url WRITE setUrl NOTIFY urlChanged FINAL)
    Q_PROPERTY(QString urlError READ urlError NOTIFY urlChanged FINAL)
    // Names of the parameters kept with the connection that Quarry does not use.
    Q_PROPERTY(QStringList unusedUrlParams READ unusedUrlParams NOTIFY urlChanged FINAL)

    // SSH tunnel section. sshAuth: "password" | "key" | "agent". sshSecretMode: 1 keychain,
    // 2 ask every time. The *Error properties are empty while the tunnel is off or the field is
    // fine; they are computed live and the dialog decides when to show them.
    Q_PROPERTY(bool sshAvailable READ sshAvailable NOTIFY sshChanged FINAL)
    Q_PROPERTY(bool sshEnabled READ sshEnabled WRITE setSshEnabled NOTIFY sshChanged FINAL)
    Q_PROPERTY(QString sshHost READ sshHost WRITE setSshHost NOTIFY sshChanged FINAL)
    Q_PROPERTY(QString sshPort READ sshPort WRITE setSshPort NOTIFY sshChanged FINAL)
    Q_PROPERTY(QString sshUser READ sshUser WRITE setSshUser NOTIFY sshChanged FINAL)
    Q_PROPERTY(QString sshAuth READ sshAuth WRITE setSshAuth NOTIFY sshChanged FINAL)
    Q_PROPERTY(QString sshKeyPath READ sshKeyPath WRITE setSshKeyPath NOTIFY sshChanged FINAL)
    Q_PROPERTY(int sshSecretMode READ sshSecretMode WRITE setSshSecretMode NOTIFY sshChanged FINAL)
    Q_PROPERTY(bool sshNeedsSecret READ sshNeedsSecret NOTIFY sshChanged FINAL)
    Q_PROPERTY(QString sshHostError READ sshHostError NOTIFY sshChanged FINAL)
    Q_PROPERTY(QString sshPortError READ sshPortError NOTIFY sshChanged FINAL)
    Q_PROPERTY(QString sshUserError READ sshUserError NOTIFY sshChanged FINAL)
    Q_PROPERTY(QString sshKeyPathError READ sshKeyPathError NOTIFY sshChanged FINAL)

public:
    enum Role {
        KeyRole = Qt::UserRole + 1,
        LabelRole,
        KindRole, // "text" | "number" | "path" | "enum" | "bool"
        RequiredRole,
        AdvancedRole,
        EnumValuesRole,
        ValueRole, // number fields are edited as text
        ErrorRole, // plain message, empty when valid (computed from the value)
        ReadOnlyRole, // the URL decides this field
    };

    explicit ConnectionFormModel(QObject *parent = nullptr);

    // `sshAvailable`: the engine has Capability::Ssh. The tunnel draft goes back to its defaults.
    // `providerId` gives the scheme of the URL; without it there is no "Connect by".
    void setFields(const std::vector<quarry::ConnectionField> &fields, bool sshAvailable = false,
                   const QString &providerId = {});
    // Fills the rows from saved values; keys the engine does not know are ignored.
    void setValues(const QVariantMap &values);
    // Typed values to store. Empty optional text/number fields are left out so defaults apply.
    QVariantMap values() const;
    QStringList secretKeys() const { return m_secretKeys; }
    bool hasSecret() const { return !m_secretKeys.isEmpty(); }
    bool hasAdvanced() const;

    bool urlAvailable() const;
    bool byUrl() const { return m_byUrl; }
    void setByUrl(bool byUrl);
    QString url() const { return m_byUrl ? m_url : urlFromFields(); }
    // Ignored by host. A pasted URL is committed at once; one being typed, when the field is left.
    void setUrl(const QString &url);
    QString urlError() const;
    QStringList unusedUrlParams() const;
    // Moves what has a field out of a valid URL. Call it before values().
    Q_INVOKABLE void commitUrl();
    // Forgets the text of the URL: an invalid one may still have a password in it.
    Q_INVOKABLE void discardUrl();

    bool sshAvailable() const { return m_sshAvailable; }
    bool sshEnabled() const { return m_sshAvailable && m_ssh.enabled; }
    QString sshHost() const { return m_ssh.host; }
    QString sshPort() const { return m_ssh.port; }
    QString sshUser() const { return m_ssh.user; }
    QString sshAuth() const { return m_ssh.auth; }
    QString sshKeyPath() const { return m_ssh.keyPath; }
    int sshSecretMode() const { return m_ssh.secretMode; }
    bool sshNeedsSecret() const { return sshEnabled() && m_ssh.auth != QLatin1String("agent"); }
    void setSshEnabled(bool enabled);
    void setSshHost(const QString &host);
    void setSshPort(const QString &port);
    void setSshUser(const QString &user);
    void setSshAuth(const QString &auth);
    void setSshKeyPath(const QString &path);
    void setSshSecretMode(int mode);
    QString sshHostError() const;
    QString sshPortError() const;
    QString sshUserError() const;
    QString sshKeyPathError() const;
    // The tunnel settings as the core sees them (what validationProblem() checks).
    quarry::SshTunnelConfig sshConfig() const;

    Q_INVOKABLE void setValue(int row, const QVariant &value);
    bool isValid() const;
    bool isDirty() const { return m_dirty; }
    bool databaseBlank() const;

    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

signals:
    void fieldsChanged();
    void validChanged();
    void dirtyChanged();
    void sshChanged();
    void urlChanged();
    // The URL had a password: it is no longer in it.
    void urlPasswordFound(const QString &password);

private:
    struct Row
    {
        quarry::ConnectionField field;
        QVariant value;
    };

    struct SshDraft
    {
        bool enabled = false;
        QString host;
        QString port = QStringLiteral("22");
        QString user;
        QString auth = QStringLiteral("password");
        QString keyPath;
        int secretMode = 1;
    };

    static bool isAddressKey(const QString &key);
    Row *rowOf(QStringView key);
    // `scheme` empty = the one of the engine.
    QString urlFromFields(const QString &scheme = {}) const;
    // The parameter's value for a row, or an invalid QVariant when it does not fit in the field.
    static QVariant valueFor(const Row &row, const QString &text);
    void rowsTouched();
    bool sshPortValid() const;
    void sshTouched();
    void setDirty(bool dirty);
    static QString kindName(quarry::ConnectionField::Kind kind);
    QString errorFor(const Row &row) const;

    std::vector<Row> m_rows;
    QStringList m_secretKeys;
    QString m_providerId;
    QString m_url; // what the user wrote; by host, kept until a field of the address changes
    QString m_urlParams; // the unused ones, "name=value&..."
    bool m_byUrl = false;
    SshDraft m_ssh;
    bool m_sshAvailable = false;
    bool m_dirty = false;
};

} // namespace quarry::ui
