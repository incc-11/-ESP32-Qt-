#ifndef DEVICESESSION_H
#define DEVICESESSION_H

#include <QByteArray>
#include <QObject>
#include <QString>
#include <QTcpSocket>

#include "linebuffer.h"

// 一条设备连接：只负责传输层——按 '\n' 分帧（处理半包/粘包），把完整的一行交给上层解析。
// 对象与 QTcpSocket 都在 NetThread 中创建和使用。
class DeviceSession : public QObject
{
    Q_OBJECT
public:
    // socket 由 QTcpServer::nextPendingConnection() 返回，本类接管其所有权
    explicit DeviceSession(QTcpSocket *socket, QObject *parent = nullptr);

    QString peerName() const;
    QString deviceId() const { return m_deviceId; }
    void setDeviceId(const QString &deviceId) { m_deviceId = deviceId; }
    bool isRegistered() const { return !m_deviceId.isEmpty(); }
    void closeSession();
    // 向设备写一帧（含结尾 '\n'）；连接不可用时返回 false
    bool sendLine(const QByteArray &line);

signals:
    void frameReceived(const QByteArray &line); // 一行完整报文（不含 '\n'）
    void badFrame(const QString &reason);       // 传输层异常：帧超长、缓冲溢出
    void closed();                              // 连接断开（只触发一次）

private slots:
    void onReadyRead();
    void onDisconnected();

private:
    QTcpSocket *m_socket = nullptr;
    LineBuffer m_buf;          // 该连接的接收缓冲（分帧规则见 common/linebuffer.h）
    QString m_deviceId;        // hello 之后才有值
    bool m_closedNotified = false;
};

#endif // DEVICESESSION_H
