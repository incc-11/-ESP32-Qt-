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

// 设备主动上报的事件（event 报文，步骤8）
struct DeviceEvent {
    QString deviceId;
    QString event;          // threshold（阈值越限）/ sensor_fault（传感器故障）/ 其它自定义事件名
    QString state;          // active（发生）/ cleared（恢复）
    QString level;          // warning / critical
    QString metric;         // temp / humi / co2（threshold 事件必填，其它事件可空）
    double  value = 0.0;
    bool    hasValue = false;
    double  threshold = 0.0;
    bool    hasThreshold = false;
    QString message;        // 报文的 msg
    qint64  tsSec = 0;      // 设备侧时间戳（秒）
};

// 告警级别与生命周期（步骤8）
enum class AlarmSeverity {
    Warning = 0,   // 警告
    Critical = 1   // 严重
};

enum class AlarmState {
    Active = 0,        // 活动、未确认
    Acknowledged = 1,  // 已确认，但尚未恢复（仍计入活动告警）
    Cleared = 2        // 已恢复（历史）
};

// 一条告警：规则通道（source="rule"）与设备事件通道（source="device"）共用同一结构
struct AlarmRecord {
    QString alarmId;       // alm-0001（递增；重启后接续库内最大编号）
    QString deviceId;
    QString metric;        // temp / humi / co2 / device
    QString title;         // 温度超限 / 湿度超限 / CO₂ 超限 / 传感器故障 ...
    QString source;        // "rule" 本地规则 / "device" 设备上报
    AlarmSeverity severity = AlarmSeverity::Warning;
    AlarmState    state = AlarmState::Active;
    double value = 0.0;          // 当前值（活动期间随遥测更新）
    double peak = 0.0;           // 活动期间最大值
    double threshold = 0.0;      // 触发阈值
    bool   hasValue = false;     // false 时界面显示 “—”
    bool   hasThreshold = false;
    qint64 startedMs = 0;        // 首次触发（本机时钟）
    qint64 updatedMs = 0;        // 最近一次更新
    qint64 ackedMs = 0;          // 人工确认时刻（0 = 未确认）
    qint64 endedMs = 0;          // 恢复时刻（0 = 仍活动）
    int    samples = 0;          // 活动期间累计采样点数
    QString message;             // 触发原因 / 恢复说明 / 事件原文
};

// 通信日志方向与级别（步骤9）
enum class LogDirection {
    Rx = 0,   // 设备 -> 监控端（收到的帧）
    Tx = 1,   // 监控端 -> 设备（下发的 cmd 帧）
    Sys = 2   // 监控端系统条目：连接/告警/命令生命周期/数据库/导出 …
};

enum class LogLevel {
    Info = 0,  // 一般信息
    Ok = 1,    // 成功（在线、ack ok、告警恢复、导出成功）
    Warn = 2,  // 警告（离线、序号异常、告警触发但为 warning）
    Error = 3  // 错误（非法帧、命令失败/超时、严重告警）
};

// 一条结构化通信日志（步骤9）：文本日志面板与「通信日志」页共用同一事件源
struct LogEntry {
    qint64 ms = 0;                         // 发生时刻（本机时钟毫秒）
    LogDirection direction = LogDirection::Sys;
    LogLevel level = LogLevel::Info;
    QString deviceId;                      // 所属设备（系统条目可能为空）
    QString type;                          // HELLO/TELEMETRY/HEARTBEAT/EVENT/ACK/CMD/BAD/ALARM/…（大写标签）
    QString summary;                       // 单行摘要（表格显示）
    QString text;                          // 仅系统条目：写入文本日志的整行文本（含 [tag] 前缀）
    QString raw;                           // 仅报文条目：原始 JSON 行（不含 '\n'）
    QString peer;                          // 仅报文条目：对端 ip:port
    int bytes = 0;                         // 报文字节数（含结尾 '\n'）；非报文条目为 0
};

Q_DECLARE_METATYPE(DeviceState)
Q_DECLARE_METATYPE(TelemetryRecord)
Q_DECLARE_METATYPE(TelemetryRow)
Q_DECLARE_METATYPE(CommandStatus)
Q_DECLARE_METATYPE(CommandRecord)
Q_DECLARE_METATYPE(DeviceEvent)
Q_DECLARE_METATYPE(AlarmSeverity)
Q_DECLARE_METATYPE(AlarmState)
Q_DECLARE_METATYPE(AlarmRecord)
Q_DECLARE_METATYPE(LogDirection)
Q_DECLARE_METATYPE(LogLevel)
Q_DECLARE_METATYPE(LogEntry)

#endif // TYPES_H
