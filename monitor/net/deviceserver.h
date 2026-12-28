#ifndef DEVICESERVER_H
#define DEVICESERVER_H

#include <QHash>
#include <QList>
#include <QObject>
#include <QString>

#include "core/deviceregistry.h"
#include "core/types.h"

class QTcpServer;
class DeviceSession;

// 网络接入层：运行在 NetThread 中
//   接受连接 -> DeviceSession 分帧 -> Protocol 解析 -> 结构化成 TelemetryRecord/事件 -> 交给 DeviceRegistry
// 只向外发信号，不碰任何界面控件。
class DeviceServer : public QObject
{
    Q_OBJECT
public:
    explicit DeviceServer(QObject *parent = nullptr);
    ~DeviceServer() override;

public slots:
    void start(quint16 port);
    void shutdown();

signals:
    // 传输层
    void listening(quint16 port);
    void listenFailed(const QString &error);
    void peerConnected(const QString &peer);
    void peerDisconnected(const QString &peer);
    void rawLine(const QString &peer, const QByteArray &line);
    void badFrame(const QString &peer, const QString &reason);
    void note(const QString &text);

    // 业务层事件（转发自 DeviceRegistry）
    void deviceOnline(const DeviceState &state);
    void deviceOffline(const QString &deviceId, const QString &reason);
    void deviceUpdated(const DeviceState &state);
    void telemetryReceived(const TelemetryRecord &rec);
    void seqAnomaly(const QString &deviceId, const QString &kind, const QString &detail);
    void unknownDevice(const QString &deviceId);
    void countsChanged(int online, int total);

private slots:
    void onNewConnection();

private:
    void onFrame(DeviceSession *session, const QByteArray &line);
    void onSessionClosed(DeviceSession *session);

    QTcpServer *m_server = nullptr;
    DeviceRegistry *m_registry = nullptr;
    QList<DeviceSession *> m_sessions;
    QHash<QString, DeviceSession *> m_byId; // device_id -> 当前会话
};

#endif // DEVICESERVER_H
