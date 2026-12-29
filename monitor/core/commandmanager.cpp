#include "commandmanager.h"

#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonValue>
#include <QStringList>
#include <QTimer>

namespace {

const int kTickMs = 50; // 超时检查粒度：3 s 时限实际触发在 3000~3050 ms 之间

QString jsonValueText(const QJsonValue &v)
{
    if (v.isDouble())
        return CommandManager::formatNumber(v.toDouble());
    if (v.isString())
        return v.toString();
    if (v.isBool())
        return v.toBool() ? QStringLiteral("true") : QStringLiteral("false");
    if (v.isArray())
        return QString::fromUtf8(QJsonDocument(v.toArray()).toJson(QJsonDocument::Compact));
    if (v.isObject())
        return QString::fromUtf8(QJsonDocument(v.toObject()).toJson(QJsonDocument::Compact));
    return QStringLiteral("null");
}

} // namespace

CommandManager::CommandManager(QObject *parent)
    : QObject(parent)
{
    qRegisterMetaType<CommandStatus>("CommandStatus");
    qRegisterMetaType<CommandRecord>("CommandRecord");

    m_tick = new QTimer(this);
    m_tick->setInterval(kTickMs);
    connect(m_tick, &QTimer::timeout, this, &CommandManager::onTick);
}

const QVector<CommandManager::CommandSpec> &CommandManager::specs()
{
    static const QVector<CommandSpec> s = {
        CommandSpec(QStringLiteral("set_sample_period"), QStringLiteral("设置采样周期"),
                    { ParamSpec(QStringLiteral("ms"), 100.0, 10000.0, true) },
                    QStringLiteral("telemetry 上报周期（毫秒），下发后设备立即切换")),
        CommandSpec(QStringLiteral("set_threshold"), QStringLiteral("设置告警阈值"),
                    { ParamSpec(QStringLiteral("temp_high"), 0.0, 80.0, false),
                      ParamSpec(QStringLiteral("humi_high"), 20.0, 100.0, false),
                      ParamSpec(QStringLiteral("co2_high"), 400.0, 5000.0, false) },
                    QStringLiteral("温度上限 ℃ / 湿度上限 % / CO₂ 上限 ppm")),
    };
    return s;
}

const CommandManager::CommandSpec *CommandManager::findSpec(const QString &name)
{
    for (const CommandSpec &s : specs()) {
        if (s.name == name)
            return &s;
    }
    return nullptr;
}

QString CommandManager::commandTitle(const QString &name)
{
    const CommandSpec *s = findSpec(name);
    return s ? s->title : name;
}

QString CommandManager::formatNumber(double v)
{
    if (qAbs(v) < 1e15 && v == static_cast<double>(static_cast<qint64>(v)))
        return QString::number(static_cast<qint64>(v));
    QString s = QString::number(v, 'f', 2);
    while (s.contains(QLatin1Char('.')) && s.endsWith(QLatin1Char('0')))
        s.chop(1);
    if (s.endsWith(QLatin1Char('.')))
        s.chop(1);
    return s;
}

bool CommandManager::validate(const QString &name, const QJsonObject &params, QString *error)
{
    auto fail = [error](const QString &msg) {
        if (error)
            *error = msg;
        return false;
    };

    const CommandSpec *spec = findSpec(name);
    if (!spec)
        return fail(QStringLiteral("未知命令：%1").arg(name));

    for (const ParamSpec &ps : spec->params) {
        if (!params.contains(ps.key))
            return fail(QStringLiteral("缺少参数 %1").arg(ps.key));
        const QJsonValue v = params.value(ps.key);
        if (!v.isDouble())
            return fail(QStringLiteral("参数 %1 必须是数值").arg(ps.key));
        const double d = v.toDouble();
        if (d < ps.min || d > ps.max) {
            return fail(QStringLiteral("参数 %1 超出范围 %2~%3（当前 %4）")
                            .arg(ps.key, formatNumber(ps.min), formatNumber(ps.max),
                                 formatNumber(d)));
        }
        if (ps.integer && d != static_cast<double>(static_cast<qint64>(d))) {
            return fail(QStringLiteral("参数 %1 必须是整数（当前 %2）")
                            .arg(ps.key, formatNumber(d)));
        }
    }
    return true;
}

QString CommandManager::formatParams(const QString &name, const QJsonObject &params)
{
    const CommandSpec *spec = findSpec(name);
    if (!spec)
        return QString::fromUtf8(QJsonDocument(params).toJson(QJsonDocument::Compact));

    QStringList parts;
    QStringList shown;
    for (const ParamSpec &ps : spec->params) {
        if (!params.contains(ps.key))
            continue;
        parts << QStringLiteral("%1=%2").arg(ps.key, jsonValueText(params.value(ps.key)));
        shown << ps.key;
    }
    // 规格之外的额外字段也带上，避免日志里看不出原貌
    for (auto it = params.begin(); it != params.end(); ++it) {
        if (!shown.contains(it.key()))
            parts << QStringLiteral("%1=%2").arg(it.key(), jsonValueText(it.value()));
    }
    return parts.join(QLatin1Char(' '));
}

QString CommandManager::statusText(CommandStatus status)
{
    switch (status) {
    case CommandStatus::Pending: return QStringLiteral("等待 ack…");
    case CommandStatus::Ok:      return QStringLiteral("成功");
    case CommandStatus::Error:   return QStringLiteral("失败");
    case CommandStatus::Timeout: return QStringLiteral("超时");
    case CommandStatus::Failed:  return QStringLiteral("未发送");
    }
    return QString();
}

void CommandManager::setTimeoutMs(int ms)
{
    if (ms < 100)
        ms = 100;
    m_timeoutMs = ms;
}

void CommandManager::setDeviceOnline(const QString &deviceId, bool online)
{
    m_online.insert(deviceId, online);
    if (online)
        return;

    // 设备掉线时，挂着等待 ack 的命令不必等满超时：立即判失败
    QStringList ids;
    for (auto it = m_pending.constBegin(); it != m_pending.constEnd(); ++it) {
        if (it.value().deviceId == deviceId)
            ids << it.key();
    }
    for (const QString &cmdId : ids)
        finishPending(cmdId, CommandStatus::Failed, -1,
                      QStringLiteral("设备离线，命令未确认"));
}

QString CommandManager::sendCommand(const QString &deviceId, const QString &name,
                                    const QJsonObject &params, QString *error)
{
    return enqueue(deviceId, name, params, 1, error);
}

bool CommandManager::canResend() const
{
    return !m_last.cmdId.isEmpty() && !m_pending.contains(m_last.cmdId);
}

QString CommandManager::resendLast(QString *error)
{
    if (m_last.cmdId.isEmpty()) {
        if (error)
            *error = QStringLiteral("还没有可重发的命令");
        return QString();
    }
    if (m_pending.contains(m_last.cmdId)) {
        if (error)
            *error = QStringLiteral("上一条命令仍在等待应答，请稍后再试");
        return QString();
    }
    return enqueue(m_last.deviceId, m_last.name, m_last.params, m_last.attempt + 1, error);
}

QString CommandManager::enqueue(const QString &deviceId, const QString &name,
                                const QJsonObject &params, int attempt, QString *error)
{
    auto fail = [error](const QString &msg) {
        if (error)
            *error = msg;
        return QString();
    };

    if (deviceId.isEmpty())
        return fail(QStringLiteral("未选择目标设备"));
    if (!m_online.value(deviceId, false))
        return fail(QStringLiteral("设备 %1 不在线").arg(deviceId));

    QString verr;
    if (!validate(name, params, &verr))
        return fail(verr);

    CommandRecord rec;
    rec.cmdId = QStringLiteral("cmd-%1").arg(++m_nextNum, 4, 10, QLatin1Char('0'));
    rec.deviceId = deviceId;
    rec.name = name;
    rec.params = params;
    rec.status = CommandStatus::Pending;
    rec.code = -1;
    rec.sentMs = QDateTime::currentMSecsSinceEpoch();
    rec.finishedMs = 0;
    rec.attempt = attempt;

    m_pending.insert(rec.cmdId, rec);
    m_last = rec;
    updateTimer();

    emit commandQueued(rec);
    emit sendRequested(rec.cmdId, rec.deviceId, rec.name, rec.params);
    emit pendingChanged(m_pending.size());
    return rec.cmdId;
}

void CommandManager::handleAck(const QString &cmdId, const QString &deviceId, bool ok,
                               int code, const QString &msg)
{
    auto it = m_pending.find(cmdId);
    if (it == m_pending.end() || it.value().deviceId != deviceId) {
        // 不存在 / 已超时 / 设备不匹配：不接受该应答，只通知上层写日志
        emit lateAck(cmdId, deviceId, ok, code, msg);
        return;
    }
    finishPending(cmdId, ok ? CommandStatus::Ok : CommandStatus::Error, code, msg);
}

void CommandManager::handleSendFailed(const QString &cmdId, const QString &deviceId,
                                      const QString &reason)
{
    Q_UNUSED(deviceId)
    finishPending(cmdId, CommandStatus::Failed, -1, QStringLiteral("发送失败：%1").arg(reason));
}

void CommandManager::finishPending(const QString &cmdId, CommandStatus status, int code,
                                   const QString &msg)
{
    auto it = m_pending.find(cmdId);
    if (it == m_pending.end())
        return;

    CommandRecord rec = it.value();
    m_pending.erase(it);
    rec.status = status;
    rec.code = code;
    rec.message = msg;
    rec.finishedMs = QDateTime::currentMSecsSinceEpoch();
    updateTimer();

    emit commandFinished(rec);
    emit pendingChanged(m_pending.size());
}

void CommandManager::onTick()
{
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    QStringList expired;
    for (auto it = m_pending.constBegin(); it != m_pending.constEnd(); ++it) {
        if (now >= it.value().sentMs + m_timeoutMs)
            expired << it.key();
    }
    for (const QString &cmdId : expired) {
        finishPending(cmdId, CommandStatus::Timeout, -1,
                      QStringLiteral("超过 %1 ms 未收到 ack（设备可能离线或未处理该命令）")
                          .arg(m_timeoutMs));
    }
    updateTimer();
}

void CommandManager::updateTimer()
{
    if (m_pending.isEmpty()) {
        m_tick->stop();
    } else if (!m_tick->isActive()) {
        m_tick->start();
    }
}
