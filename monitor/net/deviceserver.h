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
class QJsonObject;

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
    // 必须在本对象所在线程（NetThread）里调用：按 device_id 找当前会话并写一帧 cmd
    void sendCommand(const QString &cmdId, const QString &deviceId, const QString &name,
                     const QJsonObject &params);

signals:
    // 传输层
    void listening(quint16 port);
    void listenFailed(const QString &error);
    void peerConnected(const QString &peer);
    void peerDisconnected(const QString &peer);
    void rawLine(const QString &peer, const QByteArray &line);
    void rawTxLine(const QString &peer, const QByteArray &line); // 监控端下发的帧
    void badFrame(const QString &peer, const QString &reason);
    void note(const QString &text);
    // 命令通道：设备 ack 原样上报 / 下发失败（设备不在线、写 socket 失败）
    void ackReceived(const QString &cmdId, const QString &deviceId, bool ok, int code,
                     const QString &msg, qint64 tsSec);
    void commandSendFailed(const QString &cmdId, const QString &deviceId, const QString &reason);
    // 设备事件（步骤8）：event 报文校验通过后上报，由主线程的 AlarmManager 决定是否建告警
    void eventReceived(const DeviceEvent &event);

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
