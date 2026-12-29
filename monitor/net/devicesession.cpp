#include "devicesession.h"
#include "protocol.h"

#include <QHostAddress>
#include <QTimer>

DeviceSession::DeviceSession(QTcpSocket *socket, QObject *parent)
    : QObject(parent)
    , m_socket(socket)
{
    m_socket->setParent(this);
    connect(m_socket, &QTcpSocket::readyRead, this, &DeviceSession::onReadyRead);
    connect(m_socket, &QTcpSocket::disconnected, this, &DeviceSession::onDisconnected);

    // 连接建立瞬间可能已经带了数据（设备连上就发 hello），补一次读取
    if (m_socket->bytesAvailable() > 0)
        QTimer::singleShot(0, this, [this] { onReadyRead(); });
}

QString DeviceSession::peerName() const
{
    // 监听 QHostAddress::Any 时为双栈，IPv4 对端显示成 ::ffff:127.0.0.1，这里还原
    const QHostAddress addr = m_socket->peerAddress();
    bool isV4 = false;
    const quint32 v4 = addr.toIPv4Address(&isV4);
    const QString ip = isV4 ? QHostAddress(v4).toString() : addr.toString();
    return QStringLiteral("%1:%2").arg(ip).arg(m_socket->peerPort());
}

void DeviceSession::closeSession()
{
    if (!m_socket)
        return;
    m_socket->disconnectFromHost();
    if (m_socket->state() != QAbstractSocket::UnconnectedState)
        m_socket->abort();
}

bool DeviceSession::sendLine(const QByteArray &line)
{
    if (!m_socket || m_socket->state() != QAbstractSocket::ConnectedState)
        return false;
    const qint64 n = m_socket->write(line);
    if (n != line.size())
        return false;
    m_socket->flush();
    return true;
}

void DeviceSession::onReadyRead()
{
    // 对端只发数据不发换行时防止内存无限增长
    if (!m_buf.append(m_socket->readAll())) {
        emit badFrame(QStringLiteral("接收缓冲超过 %1 字节且没有换行符，已丢弃")
                          .arg(Protocol::kMaxBufferBytes));
        return;
    }

    // TCP 是字节流：一次 readyRead 可能包含半条、一条或多条消息，必须按 '\n' 循环切分
    QByteArray line;
    bool tooLong = false;
    while (m_buf.nextLine(&line, &tooLong)) {
        if (line.trimmed().isEmpty())
            continue;
        if (tooLong) {
            emit badFrame(QStringLiteral("帧超长：%1 字节（上限 %2），已丢弃")
                              .arg(line.size()).arg(Protocol::kMaxFrameBytes));
            continue;
        }
        emit frameReceived(line);
    }
}

void DeviceSession::onDisconnected()
{
    if (m_closedNotified)
        return;
    m_closedNotified = true;
    m_buf.clear();
    emit closed();
}
