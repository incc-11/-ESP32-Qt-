#include "protocol.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonParseError>

namespace Protocol {

QString typeName(MsgType type)
{
    switch (type) {
    case MsgType::Hello:     return QStringLiteral("hello");
    case MsgType::Telemetry: return QStringLiteral("telemetry");
    case MsgType::Heartbeat: return QStringLiteral("heartbeat");
    case MsgType::Event:     return QStringLiteral("event");
    case MsgType::Cmd:       return QStringLiteral("cmd");
    case MsgType::Ack:       return QStringLiteral("ack");
    default:                 return QStringLiteral("unknown");
    }
}

MsgType typeFromString(const QString &name)
{
    if (name == QLatin1String("hello"))     return MsgType::Hello;
    if (name == QLatin1String("telemetry")) return MsgType::Telemetry;
    if (name == QLatin1String("heartbeat")) return MsgType::Heartbeat;
    if (name == QLatin1String("event"))     return MsgType::Event;
    if (name == QLatin1String("cmd"))       return MsgType::Cmd;
    if (name == QLatin1String("ack"))       return MsgType::Ack;
    return MsgType::Unknown;
}

static ParseResult makeError(const QString &reason)
{
    ParseResult r;
    r.ok = false;
    r.error = reason;
    return r;
}

ParseResult parseLine(const QByteArray &line)
{
    if (line.trimmed().isEmpty())
        return makeError(QStringLiteral("空行"));
    if (line.size() > kMaxFrameBytes)
        return makeError(QStringLiteral("帧超长：%1 字节（上限 %2）").arg(line.size()).arg(kMaxFrameBytes));

    QJsonParseError perr;
    const QJsonDocument doc = QJsonDocument::fromJson(line, &perr);
    if (perr.error != QJsonParseError::NoError)
        return makeError(QStringLiteral("JSON 解析失败：%1（偏移 %2）")
                             .arg(perr.errorString()).arg(perr.offset));
    if (!doc.isObject())
        return makeError(QStringLiteral("顶层不是 JSON 对象"));

    ParseResult r;
    r.frame.root = doc.object();
    const QJsonObject &o = r.frame.root;

    const QString typeStr = o.value(QStringLiteral("type")).toString();
    r.frame.type = typeFromString(typeStr);
    if (r.frame.type == MsgType::Unknown)
        return makeError(QStringLiteral("未知或缺失的 type：'%1'").arg(typeStr));

    r.frame.deviceId = o.value(QStringLiteral("device_id")).toString().trimmed();
    if (r.frame.deviceId.isEmpty())
        return makeError(QStringLiteral("缺少 device_id"));

    if (o.contains(QStringLiteral("seq")))
        r.frame.seq = static_cast<qint64>(o.value(QStringLiteral("seq")).toDouble(-1));

    // 分类型校验必要字段
    switch (r.frame.type) {
    case MsgType::Hello:
        if (o.contains(QStringLiteral("sensors")) && !o.value(QStringLiteral("sensors")).isArray())
            return makeError(QStringLiteral("hello 的 sensors 应为数组"));
        break;
    case MsgType::Telemetry:
        if (!o.value(QStringLiteral("payload")).isObject())
            return makeError(QStringLiteral("telemetry 缺少 payload 对象"));
        break;
    case MsgType::Cmd:
        if (o.value(QStringLiteral("cmd_id")).toString().isEmpty())
            return makeError(QStringLiteral("cmd 缺少 cmd_id"));
        if (o.value(QStringLiteral("name")).toString().isEmpty())
            return makeError(QStringLiteral("cmd 缺少 name"));
        break;
    case MsgType::Ack:
        if (o.value(QStringLiteral("cmd_id")).toString().isEmpty())
            return makeError(QStringLiteral("ack 缺少 cmd_id"));
        if (o.value(QStringLiteral("status")).toString().isEmpty())
            return makeError(QStringLiteral("ack 缺少 status"));
        break;
    default:
        break;
    }

    r.ok = true;
    return r;
}

// ---------------- 组包 ----------------

static QByteArray toLine(const QJsonObject &o)
{
    QByteArray line = QJsonDocument(o).toJson(QJsonDocument::Compact);
    line.append(kLineEnd);
    return line;
}

static QJsonObject base(const QString &type, const QString &deviceId)
{
    QJsonObject o;
    o.insert(QStringLiteral("type"), type);
    o.insert(QStringLiteral("device_id"), deviceId);
    return o;
}

QByteArray makeHello(const QString &deviceId, const QStringList &sensors, const QString &fw)
{
    QJsonObject o = base(QStringLiteral("hello"), deviceId);
    o.insert(QStringLiteral("fw"), fw);
    o.insert(QStringLiteral("sensors"), QJsonArray::fromStringList(sensors));
    o.insert(QStringLiteral("seq"), 1);
    return toLine(o);
}

QByteArray makeTelemetry(const QString &deviceId, qint64 seq, qint64 tsSec, const QJsonObject &payload)
{
    QJsonObject o = base(QStringLiteral("telemetry"), deviceId);
    o.insert(QStringLiteral("seq"), seq);
    o.insert(QStringLiteral("ts"), tsSec);
    o.insert(QStringLiteral("payload"), payload);
    return toLine(o);
}

QByteArray makeHeartbeat(const QString &deviceId, qint64 seq, qint64 tsSec)
{
    QJsonObject o = base(QStringLiteral("heartbeat"), deviceId);
    o.insert(QStringLiteral("seq"), seq);
    o.insert(QStringLiteral("ts"), tsSec);
    return toLine(o);
}

QByteArray makeCmd(const QString &cmdId, const QString &deviceId, const QString &name,
                   const QJsonObject &params, qint64 seq)
{
    QJsonObject o = base(QStringLiteral("cmd"), deviceId);
    o.insert(QStringLiteral("cmd_id"), cmdId);
    o.insert(QStringLiteral("name"), name);
    o.insert(QStringLiteral("params"), params);
    o.insert(QStringLiteral("seq"), seq);
    return toLine(o);
}

QByteArray makeAck(const QString &cmdId, const QString &deviceId, bool ok, int code,
                   const QString &msg, qint64 tsSec)
{
    QJsonObject o = base(QStringLiteral("ack"), deviceId);
    o.insert(QStringLiteral("cmd_id"), cmdId);
    o.insert(QStringLiteral("status"), ok ? QStringLiteral("ok") : QStringLiteral("error"));
    o.insert(QStringLiteral("code"), code);
    o.insert(QStringLiteral("msg"), msg);
    o.insert(QStringLiteral("ts"), tsSec);
    return toLine(o);
}

QByteArray makeEvent(const QString &deviceId, qint64 seq, qint64 tsSec, const QJsonObject &fields)
{
    QJsonObject o = base(QStringLiteral("event"), deviceId);
    o.insert(QStringLiteral("seq"), seq);
    o.insert(QStringLiteral("ts"), tsSec);
    for (auto it = fields.constBegin(); it != fields.constEnd(); ++it)
        o.insert(it.key(), it.value());
    return toLine(o);
}

} // namespace Protocol
