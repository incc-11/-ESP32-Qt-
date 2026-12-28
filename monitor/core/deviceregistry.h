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
    // 在线状态下字段/活跃时间变化（新遥测、心跳、重复 hello）；按设备节流 1 s，供界面刷新"最后活跃"等列
    void deviceUpdated(const DeviceState &state);
    void telemetryReceived(const TelemetryRecord &rec);
    // kind: "跳变" / "重复" / "乱序"
    void seqAnomaly(const QString &deviceId, const QString &kind, const QString &detail);
    void unknownDevice(const QString &deviceId);
    void countsChanged(int online, int total);

private:
    // 返回 true 表示本次调用完成了 离线->在线 的状态跃迁（已发出 deviceOnline）
    bool markOnline(DeviceState &st);
    void emitUpdated(const DeviceState &st, bool force);
    void emitCounts();

    static const int kHeartbeatTimeoutMs = 12000; // 12 s 内无任何有效报文判离线
    static const int kUiUpdateIntervalMs = 1000;  // 活跃刷新节流间隔

    QHash<QString, DeviceState> m_devices;
    QHash<QString, qint64> m_lastUiEmit; // device_id -> 上次 deviceUpdated 发出时刻
    QTimer *m_scanTimer = nullptr;
    int m_onlineCount = 0;
};

#endif // DEVICEREGISTRY_H
