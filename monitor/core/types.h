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

// 入库/查历史用的扁平行：把 TelemetryRecord.payload 拆成 4 个定长指标列
// 字段下标顺序与 telemetrystore.h 里的 Metric 枚举（temp/humi/light/co2）一致
enum TelemetryField {
    FieldTemp = 0,
    FieldHumi,
    FieldLight,
    FieldCo2,
    FieldCount
};

struct TelemetryRow {
    qint64  id = 0;                 // SQLite 自增主键（入库前为 0，查询时带出）
    QString deviceId;
    qint64  seq = -1;
    qint64  devTsSec = 0;           // 设备上报的 ts（秒）
    qint64  recvMs = 0;             // 监控端接收时刻（毫秒，本地时钟）
    double  value[FieldCount] = {0.0, 0.0, 0.0, 0.0};
    quint8  validMask = 0;          // bit i 置位 = value[i] 有效；无效指标入库为 NULL，不补 0
    QString payload;                // 原始 payload JSON（紧凑），便于事后追溯未知字段

    bool has(int field) const { return (validMask & (1u << field)) != 0; }
    void set(int field, double v)
    {
        value[field] = v;
        validMask |= static_cast<quint8>(1u << field);
    }
};

Q_DECLARE_METATYPE(DeviceState)
Q_DECLARE_METATYPE(TelemetryRecord)
Q_DECLARE_METATYPE(TelemetryRow)

#endif // TYPES_H
