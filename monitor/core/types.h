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

// 一条下发命令的生命周期（步骤7）
enum class CommandStatus {
    Pending = 0,   // 已发出，等待设备 ack
    Ok,            // ack status=ok
    Error,         // ack status=error（code: 1 未知命令 / 2 参数越界 …）
    Timeout,       // 超过时限未收到 ack
    Failed         // 未真正发出（设备离线 / 发送失败 / 等待途中设备掉线）
};

// 命令记录：既用于内部等待表，也直接给命令记录表显示
struct CommandRecord {
    QString      cmdId;
    QString      deviceId;
    QString      name;            // 协议命令名，如 set_sample_period
    QJsonObject  params;
    CommandStatus status = CommandStatus::Pending;
    int          code = -1;       // ack.code；未收到 ack 为 -1
    QString      message;         // ack.msg 或本地失败/超时说明
    qint64       sentMs = 0;
    qint64       finishedMs = 0;  // 0 表示仍在等待
    int          attempt = 1;     // 第几次尝试（“重试上次”递增）
};

Q_DECLARE_METATYPE(DeviceState)
Q_DECLARE_METATYPE(TelemetryRecord)
Q_DECLARE_METATYPE(TelemetryRow)
Q_DECLARE_METATYPE(CommandStatus)
Q_DECLARE_METATYPE(CommandRecord)

#endif // TYPES_H
