#ifndef PROTOCOL_H
#define PROTOCOL_H

#include <QByteArray>
#include <QJsonObject>
#include <QString>
#include <QStringList>

// 设备与 Qt 端共用的消息协议（NDJSON：一行一个 JSON，UTF-8，结尾 '\n'）。
// 规则说明见 docs/protocol.md。
namespace Protocol {

const int kMaxFrameBytes   = 4096;       // 单帧最大字节数（不含换行符），超出视为非法帧
const int kMaxBufferBytes  = 64 * 1024;  // 单个连接接收缓冲上限，超出清空
const char kLineEnd        = '\n';       // 帧分隔符

enum class MsgType {
    Unknown = 0,
    Hello,       // 设备 -> Qt：注册身份
    Telemetry,   // 设备 -> Qt：传感器数据
    Heartbeat,   // 设备 -> Qt：心跳
    Event,       // 设备 -> Qt：告警/事件
    Cmd,         // Qt -> 设备：控制/配置命令
    Ack          // 设备 -> Qt：命令应答
};

QString typeName(MsgType type);
MsgType typeFromString(const QString &name);

struct Frame {
    MsgType type = MsgType::Unknown;
    QString deviceId;
    qint64  seq = -1;
    QJsonObject root;
};

struct ParseResult {
    bool ok = false;
    Frame frame;
    QString error;   // ok == false 时的错误原因
};

// 解析一行（不含换行符），失败时 ok=false 并给出 error
ParseResult parseLine(const QByteArray &line);

// 组包：返回完整一帧（含结尾 '\n'），可直接写入 socket
QByteArray makeHello(const QString &deviceId, const QStringList &sensors, const QString &fw = QStringLiteral("1.0"));
QByteArray makeTelemetry(const QString &deviceId, qint64 seq, qint64 tsSec, const QJsonObject &payload);
QByteArray makeHeartbeat(const QString &deviceId, qint64 seq, qint64 tsSec);
QByteArray makeCmd(const QString &cmdId, const QString &deviceId, const QString &name,
                   const QJsonObject &params, qint64 seq = 0);
QByteArray makeAck(const QString &cmdId, const QString &deviceId, bool ok, int code,
                   const QString &msg, qint64 tsSec);
// 设备事件：fields 可含 event / state / level / metric / value / threshold / msg（步骤8）
QByteArray makeEvent(const QString &deviceId, qint64 seq, qint64 tsSec, const QJsonObject &fields);

} // namespace Protocol

#endif // PROTOCOL_H
