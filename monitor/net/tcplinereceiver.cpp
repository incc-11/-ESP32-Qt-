#include "tcplinereceiver.h"
#include "protocol.h"

#include <QHostAddress>

TcpLineReceiver::TcpLineReceiver(QObject *parent)
    : QObject(parent)
{
    connect(&m_server, &QTcpServer::newConnection, this, &TcpLineReceiver::onNewConnection);
}

bool TcpLineReceiver::listen(quint16 port, QString *errorOut)
{
    if (m_server.isListening())
        m_server.close();
    if (!m_server.listen(QHostAddress::Any, port)) {
        if (errorOut)
            *errorOut = m_server.errorString();
        return false;
    }
    return true;
}

void TcpLineReceiver::stop()
{
    const QList<QTcpSocket *> sockets = m_buffers.keys();
    for (QTcpSocket *s : sockets) {
        s->disconnectFromHost();
        s->deleteLater();
    }
    m_buffers.clear();
    if (m_server.isListening())
        m_server.close();
}

quint16 TcpLineReceiver::serverPort() const
{
    return m_server.serverPort();
}

int TcpLineReceiver::connectionCount() const
{
    return m_buffers.size();
}

QString TcpLineReceiver::peerName(QTcpSocket *socket)
{
    // 监听 QHostAddress::Any 时为双栈，IPv4 对端会显示成 ::ffff:127.0.0.1，这里还原成点分十进制
    const QHostAddress addr = socket->peerAddress();
    bool isV4 = false;
    const quint32 v4 = addr.toIPv4Address(&isV4);
    const QString ip = isV4 ? QHostAddress(v4).toString() : addr.toString();
    return QStringLiteral("%1:%2").arg(ip).arg(socket->peerPort());
}

void TcpLineReceiver::onNewConnection()
{
    while (QTcpSocket *socket = m_server.nextPendingConnection()) {
        m_buffers.insert(socket, QByteArray());
        connect(socket, &QTcpSocket::readyRead, this, &TcpLineReceiver::onReadyRead);
        connect(socket, &QTcpSocket::disconnected, this, &TcpLineReceiver::onDisconnected);
        emit peerConnected(peerName(socket));
    }
}

void TcpLineReceiver::onReadyRead()
{
    QTcpSocket *socket = qobject_cast<QTcpSocket *>(sender());
    if (!socket)
        return;

    const QString peer = peerName(socket);
    QByteArray &buf = m_buffers[socket];
    buf.append(socket->readAll());

    // 防止对端只发数据不发换行导致内存无限增长
    if (buf.size() > Protocol::kMaxBufferBytes) {
        buf.clear();
        emit badFrame(peer, QStringLiteral("接收缓冲超过 %1 字节且没有换行符，已丢弃")
                                .arg(Protocol::kMaxBufferBytes));
        return;
    }

    // TCP 是字节流：一次 readyRead 可能包含半条、一条或多条消息，必须按 '\n' 循环切分
    int pos = -1;
    while ((pos = buf.indexOf(Protocol::kLineEnd)) >= 0) {
        QByteArray line = buf.left(pos);
        buf.remove(0, pos + 1);

        if (line.endsWith('\r'))
            line.chop(1);
        if (line.trimmed().isEmpty())
            continue;

        if (line.size() > Protocol::kMaxFrameBytes) {
            emit badFrame(peer, QStringLiteral("帧超长：%1 字节（上限 %2），已丢弃")
                                    .arg(line.size()).arg(Protocol::kMaxFrameBytes));
            continue;
        }
        emit lineReceived(peer, line);
    }
}

void TcpLineReceiver::onDisconnected()
{
    QTcpSocket *socket = qobject_cast<QTcpSocket *>(sender());
    if (!socket)
        return;

    const QString peer = peerName(socket);
    m_buffers.remove(socket);
    socket->deleteLater();
    emit peerDisconnected(peer);
}
