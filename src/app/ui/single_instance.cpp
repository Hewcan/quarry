#include "single_instance.h"

#include <QCryptographicHash>
#include <QDataStream>
#include <QDir>
#include <QLocalServer>
#include <QLocalSocket>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

namespace quarry::ui {

namespace {
constexpr int kConnectMs = 500;
constexpr int kReplyMs = 3000;
constexpr qint64 kMaxMessageBytes = 256LL * 1024;
} // namespace

QString SingleInstance::defaultName()
{
    const QByteArray home = QDir::homePath().toUtf8();
    const QByteArray hash = QCryptographicHash::hash(home, QCryptographicHash::Sha1).toHex();
    return QStringLiteral("quarry-") + QString::fromLatin1(hash.left(16));
}

bool SingleInstance::send(const QString &name, const QStringList &files)
{
    QLocalSocket socket;
    socket.connectToServer(name);
    if (!socket.waitForConnected(kConnectMs))
        return false;
#ifdef Q_OS_WIN
    // Only the process the user just started may let the other one come to the front.
    AllowSetForegroundWindow(ASFW_ANY);
#endif
    QByteArray message;
    QDataStream out(&message, QIODevice::WriteOnly);
    out << files;
    socket.write(message);
    if (!socket.waitForBytesWritten(kReplyMs))
        return false;
    // The other side hangs up once it has the whole list.
    return socket.state() == QLocalSocket::UnconnectedState || socket.waitForDisconnected(kReplyMs);
}

bool SingleInstance::listen(const QString &name)
{
    if (!m_server) {
        m_server = new QLocalServer(this);
        m_server->setSocketOptions(QLocalServer::UserAccessOption);
        connect(m_server, &QLocalServer::newConnection, this, [this] {
            while (QLocalSocket *socket = m_server->nextPendingConnection()) {
                connect(socket, &QLocalSocket::disconnected, socket, &QObject::deleteLater);
                const auto read = [this, socket] {
                    QDataStream in(socket);
                    in.startTransaction();
                    QStringList files;
                    in >> files;
                    if (!in.commitTransaction()) {
                        if (socket->bytesAvailable() > kMaxMessageBytes)
                            socket->abort();
                        return;
                    }
                    socket->disconnectFromServer();
                    if (!files.isEmpty())
                        emit received(files);
                };
                connect(socket, &QLocalSocket::readyRead, this, read);
                read();
            }
        });
    }
    if (m_server->listen(name))
        return true;
    // A socket file left behind by a crash (Unix).
    QLocalServer::removeServer(name);
    return m_server->listen(name);
}

} // namespace quarry::ui
