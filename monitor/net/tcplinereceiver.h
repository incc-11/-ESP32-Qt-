#ifndef TCPLINERECEIVER_H
#define TCPLINERECEIVER_H

#include <QByteArray>
#include <QHash>
#include <QObject>
#include <QString>
#include <QTcpServer>
#include <QTcpSocket>

// 步骤1：最小可用的 TCP 行接收器
// 监听端口 -> 接受任意多个设备连接 -> 按 '\n' 分帧 -> 发出完整的一行（不含换行符）
// 分帧缓冲放在这里，后续步骤迁移到 NetThread 时逻辑不变。
class TcpLineReceiver : public QObject
{
    Q_OBJECT
public:
    explicit TcpLineReceiver(QObject *parent = nullptr);

    // 监听所有网卡；失败时通过 errorOut 返回原因
    bool listen(quint16 port, QString *errorOut = nullptr);
    void stop();
    quint16 serverPort() const;
    int connectionCount() const;

signals:
    void peerConnected(const QString &peer);
    void peerDisconnected(const QString &peer);
    void lineReceived(const QString &peer, const QByteArray &line); // 一行完整报文（无 '\n'）
    void badFrame(const QString &peer, const QString &reason);     // 传输层异常（帧超长等）

private slots:
    void onNewConnection();
    void onReadyRead();
    void onDisconnected();

private:
    static QString peerName(QTcpSocket *socket);

    QTcpServer m_server;
    QHash<QTcpSocket *, QByteArray> m_buffers; // 每个连接一个接收缓冲（处理半包/粘包）
};

#endif // TCPLINERECEIVER_H
