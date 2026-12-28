#ifndef DEVICEREGISTRY_H
#define DEVICEREGISTRY_H

#include <QHash>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QTimer>

#include "types.h"

// 设备注册表：维护设备在线状态、最近活跃时间、遥测序号连续性
// 运行在 NetThread 中（由 DeviceServer 创建并驱动），不接触任何 UI。
class DeviceRegistry : public QObject
{
    Q_OBJECT
public:
    explicit DeviceRegistry(QObject *parent = nullptr);

    void start();                 // 启动心跳扫描定时器（1 s 一次）
    void stop();

    int onlineCount() const { return m_onlineCount; }
    int totalCount() const { return m_devices.size(); }
    static int heartbeatTimeoutMs() { return kHeartbeatTimeoutMs; }

public slots:
    void onHello(const QString &deviceId, const QString &peer,
                 const QString &fw, const QStringList &sensors);
    void onHeartbeat(const QString &deviceId);
    void onTelemetry(const QString &deviceId, const TelemetryRecord &rec);
    void onSessionClosed(const QString &deviceId, const QString &reason);
    void onScan();                // 心跳超时判定

signals:
    void deviceOnline(const DeviceState &state);
    void deviceOffline(const QString &deviceId, const QString &reason);
    void telemetryReceived(const TelemetryRecord &rec);
    // kind: "跳变" / "重复" / "乱序"
    void seqAnomaly(const QString &deviceId, const QString &kind, const QString &detail);
    void unknownDevice(const QString &deviceId);
    void countsChanged(int online, int total);

private:
    void markOnline(DeviceState &st);
    void emitCounts();

    static const int kHeartbeatTimeoutMs = 12000; // 12 s 内无任何有效报文判离线

    QHash<QString, DeviceState> m_devices;
    QTimer *m_scanTimer = nullptr;
    int m_onlineCount = 0;
};

#endif // DEVICEREGISTRY_H
