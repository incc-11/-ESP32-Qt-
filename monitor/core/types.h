#ifndef TYPES_H
#define TYPES_H

#include <QJsonObject>
#include <QMetaType>
#include <QString>
#include <QStringList>

// 设备状态（由 DeviceRegistry 维护，跨线程以信号传递）
struct DeviceState {
    QString     deviceId;      // 设备标识，如 sim-01
    QString     peer;          // 连接对端 ip:port
    QString     fw;            // 固件版本
    QStringList sensors;       // 上报的传感器名
    qint64      firstSeenMs = 0;  // 首次上线时刻（毫秒）
    qint64      lastSeenMs  = 0;  // 最近一次有效报文时刻（毫秒）
    qint64      lastSeq = -1;     // 最近一条 telemetry 的 seq
    bool        online = false;
};

// 一条遥测数据（步骤5 曲线、步骤6 入库都直接使用）
struct TelemetryRecord {
    QString     deviceId;
    qint64      seq = -1;
    qint64      recvMs = 0;    // Qt 收到时刻（本地时钟）
    qint64      devTsSec = 0;  // 设备上报的 ts（秒）
    QJsonObject payload;       // 原始 payload，如 {"temp":25.3,"humi":48.2,"light":320}
};

Q_DECLARE_METATYPE(DeviceState)
Q_DECLARE_METATYPE(TelemetryRecord)

#endif // TYPES_H
