#include "nodesim.h"
#include "protocol.h"

#include <QAbstractSocket>
#include <QDateTime>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QRandomGenerator>
#include <QTime>
#include <QtMath>

namespace {
const int kHeartbeatMs = 5000;   // 心跳周期（与协议约定一致：5 s 一次，监控端 12 s 超时）
const int kRetryDelayMs = 3000;  // 断开/失败后重连间隔
const int kMinPeriodMs = 100;
const int kMaxPeriodMs = 10000;

// 阈值参数的合法范围（与监控端 CommandManager::specs 对齐）
const double kMinTempHigh = 0.0;
const double kMaxTempHigh = 80.0;
const double kMinHumiHigh = 20.0;
const double kMaxHumiHigh = 100.0;
const double kMinCo2High  = 400.0;
const double kMaxCo2High  = 5000.0;

QString fmtNum(double v)
{
    if (v == static_cast<double>(qRound64(v)))
        return QString::number(qRound64(v));
    QString s = QString::number(v, 'f', 1);
    return s;
}

QString metricName(const QString &metric)
{
    if (metric == QLatin1String("temp"))
        return QStringLiteral("温度");
    if (metric == QLatin1String("humi"))
        return QStringLiteral("湿度");
    if (metric == QLatin1String("co2"))
        return QStringLiteral("CO₂");
    return metric;
}

QString metricUnitText(const QString &metric)
{
    if (metric == QLatin1String("temp"))
        return QStringLiteral("℃");
    if (metric == QLatin1String("humi"))
        return QStringLiteral("%");
    if (metric == QLatin1String("co2"))
        return QStringLiteral("ppm");
    return QString();
}
} // namespace

NodeSim::NodeSim(const Profile &profile, QObject *parent)
    : QObject(parent)
    , m_profile(profile)
{
    initData();

    m_telemetryTimer = new QTimer(this);
    m_telemetryTimer->setTimerType(Qt::PreciseTimer);
    connect(m_telemetryTimer, &QTimer::timeout, this, &NodeSim::onSendTelemetry);

    m_heartbeatTimer = new QTimer(this);
    connect(m_heartbeatTimer, &QTimer::timeout, this, &NodeSim::onSendHeartbeat);

    m_dropTimer = new QTimer(this);
    m_dropTimer->setSingleShot(true);
    connect(m_dropTimer, &QTimer::timeout, this, &NodeSim::onPeriodicDrop);

    m_retryTimer = new QTimer(this);
    m_retryTimer->setSingleShot(true);
    connect(m_retryTimer, &QTimer::timeout, this, &NodeSim::onReconnectTimeout);
}

double NodeSim::randUnit() const
{
    return QRandomGenerator::global()->generateDouble();
}

void NodeSim::initData()
{
    // 初始值在基线附近加一点抖动，三个节点看起来不会完全一样
    m_temp = m_profile.tempBase + (randUnit() - 0.5) * 0.6;
    m_humi = m_profile.humiBase + (randUnit() - 0.5) * 2.0;
    m_co2 = 600.0 + (randUnit() - 0.5) * 40.0;
    m_light = 300.0;
    m_tempWalk = 0.0;
    m_humiWalk = 0.0;
    m_co2Walk = 0.0;
    m_phaseSec = randUnit() * 120.0; // 各节点相位错开
}

QString NodeSim::linkStateText() const
{
    switch (m_linkState) {
    case LinkState::Stopped:       return QStringLiteral("未启动");
    case LinkState::Connecting:    return QStringLiteral("连接中…");
    case LinkState::Connected:     return QStringLiteral("已连接");
    case LinkState::WaitingRetry:  return QStringLiteral("等待重连");
    }
    return QString();
}

void NodeSim::ensureSocket()
{
    if (m_socket)
        return;
    m_socket = new QTcpSocket(this);
    connect(m_socket, &QTcpSocket::connected, this, &NodeSim::onConnected);
    connect(m_socket, &QTcpSocket::disconnected, this, &NodeSim::onDisconnected);
    connect(m_socket, &QTcpSocket::readyRead, this, &NodeSim::onReadyRead);
    connect(m_socket, QOverload<QAbstractSocket::SocketError>::of(&QAbstractSocket::error),
            this, &NodeSim::onSocketError);
}

void NodeSim::start(const QString &host, quint16 port)
{
    m_host = host;
    m_port = port;
    m_running = true;
    ensureSocket();
    if (m_socket->state() == QAbstractSocket::ConnectedState) {
        emit updated();
        return;
    }
    connectToHost();
}

void NodeSim::connectToHost()
{
    ensureSocket();
    setLinkState(LinkState::Connecting);
    setLastEvent(QStringLiteral("连接 %1:%2 …").arg(m_host).arg(m_port));
    m_socket->connectToHost(m_host, m_port);
    emit updated();
}

void NodeSim::stop()
{
    m_running = false;
    m_telemetryTimer->stop();
    m_heartbeatTimer->stop();
    m_dropTimer->stop();
    m_retryTimer->stop();
    m_rx.clear();
    if (m_socket) {
        if (m_socket->state() != QAbstractSocket::UnconnectedState)
            m_socket->abort();
    }
    setLastEvent(QStringLiteral("已停止"));
    setLinkState(LinkState::Stopped);
    emit updated();
}

void NodeSim::scheduleRetry()
{
    if (!m_running)
        return;
    if (!m_autoReconnect) {
        setLinkState(LinkState::Stopped);
        emit updated();
        return;
    }
    if (m_retryTimer->isActive())
        return;
    setLinkState(LinkState::WaitingRetry);
    m_retryTimer->start(kRetryDelayMs);
    emit updated();
}

void NodeSim::setLinkState(LinkState st)
{
    if (m_linkState == st)
        return;
    m_linkState = st;
    emit updated();
}

void NodeSim::setLastEvent(const QString &text)
{
    m_lastEvent = text;
    emit updated();
}

void NodeSim::onReconnectTimeout()
{
    if (!m_running)
        return;
    ensureSocket();
    if (m_socket->state() == QAbstractSocket::UnconnectedState)
        connectToHost();
}

void NodeSim::onConnected()
{
    m_rx.clear();
    m_retryTimer->stop();
    m_telSeq = 0; // 新会话：telemetry 序号从 1 重新开始
    m_hbSeq = 0;
    m_eventSeq = 0;
    // 新会话重新评估阈值事件：若仍越限，下一帧遥测后会重新上报 active（监控端本地规则会自行去重）
    m_evtTempActive = false;
    m_evtHumiActive = false;
    m_evtCo2Active = false;

    static const QStringList kSensors = {QStringLiteral("temp"), QStringLiteral("humi"),
                                         QStringLiteral("light"), QStringLiteral("co2")};
    sendLine(Protocol::makeHello(m_profile.deviceId, kSensors, m_profile.fw));

    m_telemetryTimer->start(m_periodMs);
    m_heartbeatTimer->start(kHeartbeatMs);
    if (m_profile.dropEverySec > 0)
        m_dropTimer->start(m_profile.dropEverySec * 1000);

    setLastEvent(QStringLiteral("已连接，hello 已发送，周期 %1 ms").arg(m_periodMs));
    setLinkState(LinkState::Connected);
    emit log(QStringLiteral("%1 已连接 %2:%3，周期 %4 ms")
                 .arg(m_profile.deviceId, m_host).arg(m_port).arg(m_periodMs));
}

void NodeSim::onDisconnected()
{
    m_telemetryTimer->stop();
    m_heartbeatTimer->stop();
    m_dropTimer->stop();
    m_rx.clear();

    if (!m_running) {
        setLinkState(LinkState::Stopped);
        return;
    }
    emit log(QStringLiteral("%1 连接断开，%2").arg(m_profile.deviceId,
                                                    m_autoReconnect ? QStringLiteral("3 s 后重连")
                                                                    : QStringLiteral("自动重连已关闭")));
    setLastEvent(QStringLiteral("连接断开"));
    scheduleRetry();
}

void NodeSim::onSocketError(QAbstractSocket::SocketError error)
{
    Q_UNUSED(error)
    const QString err = m_socket ? m_socket->errorString() : QStringLiteral("未知错误");
    emit log(QStringLiteral("%1 连接错误：%2").arg(m_profile.deviceId, err));
    setLastEvent(QStringLiteral("连接错误：%1").arg(err));
    if (m_running)
        scheduleRetry();
}

void NodeSim::onReadyRead()
{
    if (!m_socket)
        return;
    if (!m_rx.append(m_socket->readAll())) {
        emit log(QStringLiteral("%1 接收缓冲溢出，已清空").arg(m_profile.deviceId));
        return;
    }
    QByteArray line;
    bool tooLong = false;
    while (m_rx.nextLine(&line, &tooLong)) {
        if (line.trimmed().isEmpty())
            continue;
        if (tooLong) {
            emit log(QStringLiteral("%1 收到超长帧，已忽略").arg(m_profile.deviceId));
            continue;
        }
        handleLine(line);
    }
}

void NodeSim::sendLine(const QByteArray &line)
{
    if (!m_socket || m_socket->state() != QAbstractSocket::ConnectedState)
        return;
    m_socket->write(line);
    m_socket->flush();
}

void NodeSim::handleLine(const QByteArray &line)
{
    const Protocol::ParseResult r = Protocol::parseLine(line);
    if (!r.ok) {
        emit log(QStringLiteral("%1 收到无法解析的帧：%2").arg(m_profile.deviceId, r.error));
        return;
    }
    if (r.frame.type == Protocol::MsgType::Cmd)
        handleCmd(r.frame.root);
    // ack 只在监控端发 cmd 时才会出现，设备侧收到 ack 属于协议违例，忽略即可
}

void NodeSim::handleCmd(const QJsonObject &root)
{
    const QString cmdId = root.value(QStringLiteral("cmd_id")).toString();
    const QString name = root.value(QStringLiteral("name")).toString();
    const QJsonObject params = root.value(QStringLiteral("params")).toObject();

    // 故障注入：模拟设备没收到/没处理命令，不回 ack（用于验证监控端 3 s 超时与重发）
    if (m_ignoreAckOnce) {
        m_ignoreAckOnce = false;
        setLastEvent(QStringLiteral("已注入：忽略 cmd[%1]（不回 ack）").arg(cmdId));
        emit log(QStringLiteral("%1 ← cmd[%2] %3：故障注入生效，不执行也不回 ack")
                     .arg(m_profile.deviceId, cmdId, name));
        return;
    }

    bool ok = false;
    int code = 0;
    QString msg;

    if (name == QLatin1String("set_sample_period")) {
        const int ms = params.value(QStringLiteral("ms")).toInt(-1);
        if (ms < kMinPeriodMs || ms > kMaxPeriodMs) {
            code = 2;
            msg = QStringLiteral("ms 超出范围 %1~%2").arg(kMinPeriodMs).arg(kMaxPeriodMs);
        } else {
            ok = true;
            msg = QStringLiteral("sample_period_ms=%1").arg(ms);
            applyPeriod(ms);
        }
    } else if (name == QLatin1String("set_threshold")) {
        const QJsonValue tv = params.value(QStringLiteral("temp_high"));
        const QJsonValue hv = params.value(QStringLiteral("humi_high"));
        const QJsonValue cv = params.value(QStringLiteral("co2_high"));
        if (!tv.isDouble() || !hv.isDouble() || !cv.isDouble()) {
            code = 2;
            msg = QStringLiteral("缺少或非法阈值参数（temp_high/humi_high/co2_high 需为数值）");
        } else if (tv.toDouble() < kMinTempHigh || tv.toDouble() > kMaxTempHigh) {
            code = 2;
            msg = QStringLiteral("temp_high 超出范围 %1~%2")
                      .arg(fmtNum(kMinTempHigh), fmtNum(kMaxTempHigh));
        } else if (hv.toDouble() < kMinHumiHigh || hv.toDouble() > kMaxHumiHigh) {
            code = 2;
            msg = QStringLiteral("humi_high 超出范围 %1~%2")
                      .arg(fmtNum(kMinHumiHigh), fmtNum(kMaxHumiHigh));
        } else if (cv.toDouble() < kMinCo2High || cv.toDouble() > kMaxCo2High) {
            code = 2;
            msg = QStringLiteral("co2_high 超出范围 %1~%2")
                      .arg(fmtNum(kMinCo2High), fmtNum(kMaxCo2High));
        } else {
            m_tempHigh = tv.toDouble();
            m_humiHigh = hv.toDouble();
            m_co2High = cv.toDouble();
            ok = true;
            msg = QStringLiteral("temp_high=%1 humi_high=%2 co2_high=%3")
                      .arg(fmtNum(m_tempHigh), fmtNum(m_humiHigh), fmtNum(m_co2High));
        }
    } else {
        code = 1;
        msg = QStringLiteral("未知命令：%1").arg(name);
    }

    if (ok)
        ++m_acksReceived;

    sendLine(Protocol::makeAck(cmdId, m_profile.deviceId, ok, code, msg,
                               QDateTime::currentSecsSinceEpoch()));

    setLastEvent(QStringLiteral("cmd %1 → ack %2").arg(name, ok ? QStringLiteral("ok") : QStringLiteral("error")));
    emit log(QStringLiteral("%1 ← cmd[%2] %3(%4) → ack %5：%6")
                 .arg(m_profile.deviceId, cmdId, name,
                      QString::fromUtf8(QJsonDocument(params).toJson(QJsonDocument::Compact)),
                      ok ? QStringLiteral("ok") : QStringLiteral("error"), msg));
}

void NodeSim::applyPeriod(int ms)
{
    m_periodMs = qBound(kMinPeriodMs, ms, kMaxPeriodMs);
    if (m_telemetryTimer->isActive())
        m_telemetryTimer->start(m_periodMs); // 重新计时，避免旧周期残留
    emit updated();
}

void NodeSim::setPeriodMs(int ms)
{
    applyPeriod(ms);
}

void NodeSim::stepData()
{
    m_phaseSec += m_periodMs / 1000.0;

    // 温度：基线 + 缓慢正弦（周期 120 s，模拟昼夜/环境缓慢变化）+ 随机游走（每步 ±0.3，带阻尼）
    m_tempWalk = qBound(-1.5, m_tempWalk * 0.98 + (randUnit() - 0.5) * 0.6, 1.5);
    m_temp = qBound(15.0, m_profile.tempBase
                              + m_profile.tempAmp * qSin(2.0 * M_PI * m_phaseSec / 120.0)
                              + m_tempWalk,
                    45.0);

    // 湿度：与温度反向变化（温度高则湿度低）+ 随机游走
    const double humiTarget = m_profile.humiBase - (m_temp - m_profile.tempBase) * 1.8;
    m_humiWalk = qBound(-2.0, m_humiWalk * 0.98 + (randUnit() - 0.5) * 1.0, 2.0);
    m_humi = qBound(30.0, humiTarget + m_humiWalk, 85.0);

    // 光照：按本机时间做昼夜曲线，6:00–18:00 为正弦半波，夜间落到 0~50 lx
    const QTime now = QTime::currentTime();
    const double hour = now.hour() + now.minute() / 60.0;
    double dayFactor = qSin(M_PI * (hour - 6.0) / 12.0);
    if (dayFactor < 0.0)
        dayFactor = 0.0;
    m_light = qBound(0.0, 30.0 + 1150.0 * dayFactor + (randUnit() - 0.5) * 30.0, 1200.0);

    // CO2：基线 600 缓慢游走，限幅 400~1200
    m_co2Walk = qBound(-60.0, m_co2Walk * 0.99 + (randUnit() - 0.5) * 24.0, 60.0);
    m_co2 = qBound(400.0, 600.0 + m_co2Walk, 1200.0);
}

void NodeSim::onSendTelemetry()
{
    if (m_linkState != LinkState::Connected || m_pauseTelemetry)
        return;

    stepData();

    // 故障注入①：发一行语法错误的 JSON（故意少了右括号）
    if (m_badJsonOnce) {
        m_badJsonOnce = false;
        const QByteArray bad = QByteArray("{\"type\":\"telemetry\",\"device_id\":\"")
                               + m_profile.deviceId.toUtf8()
                               + "\",\"payload\":{\"temp\":25.0\n";
        sendLine(bad);
        setLastEvent(QStringLiteral("已注入：非法 JSON"));
        emit log(QStringLiteral("%1 已注入：非法 JSON").arg(m_profile.deviceId));
        ++m_telemetrySent;
        emit updated();
        return;
    }

    // 故障注入②：重复序号（复用上一次的 seq，监控端应报"序号重复"）
    if (m_dupSeqOnce) {
        m_dupSeqOnce = false;
        if (m_telSeq == 0)
            ++m_telSeq; // 还没有历史 seq 时先发一条正常的
    } else {
        ++m_telSeq;
    }

    const double tempVal = qRound(m_temp * 10.0) / 10.0;
    const double humiVal = qRound(m_humi * 10.0) / 10.0;
    const int lightVal = qRound(m_light);
    const int co2Val = qRound(m_co2);

    QJsonObject payload;
    payload.insert(QStringLiteral("temp"), tempVal);
    payload.insert(QStringLiteral("humi"), humiVal);
    payload.insert(QStringLiteral("light"), lightVal);
    payload.insert(QStringLiteral("co2"), co2Val);

    const QByteArray frame = Protocol::makeTelemetry(m_profile.deviceId, m_telSeq,
                                                     QDateTime::currentSecsSinceEpoch(), payload);

    // 故障注入③：半包拆发——先写前半段（不含换行），300 ms 后再写后半段
    if (m_halfPacketOnce) {
        m_halfPacketOnce = false;
        const int cut = frame.size() / 2;
        m_socket->write(frame.left(cut));
        const QByteArray rest = frame.mid(cut);
        QTimer::singleShot(300, this, [this, rest] {
            if (m_socket && m_socket->state() == QAbstractSocket::ConnectedState)
                m_socket->write(rest);
        });
        setLastEvent(QStringLiteral("已注入：半包拆发（300 ms 后补末尾）"));
        emit log(QStringLiteral("%1 已注入：半包拆发").arg(m_profile.deviceId));
    } else {
        sendLine(frame);
    }

    ++m_telemetrySent;
    emit updated();

    // 设备侧阈值事件（步骤8）：先发遥测再发 event，监控端因此先跑本地规则；同回差下设备 active 与规则告警重合，由监控端去重
    evalThresholdEvent(QStringLiteral("temp"), tempVal, m_tempHigh, 0.5, 3.0, m_evtTempActive);
    evalThresholdEvent(QStringLiteral("humi"), humiVal, m_humiHigh, 2.0, 8.0, m_evtHumiActive);
    evalThresholdEvent(QStringLiteral("co2"), double(co2Val), m_co2High, 50.0, 300.0, m_evtCo2Active);
}

void NodeSim::sendEventFrame(const QString &event, const QString &state, const QString &level,
                             const QString &metric, bool hasValue, double value,
                             bool hasThreshold, double threshold, const QString &msg)
{
    if (!m_socket || m_socket->state() != QAbstractSocket::ConnectedState)
        return;
    QJsonObject fields;
    fields.insert(QStringLiteral("event"), event);
    fields.insert(QStringLiteral("state"), state);
    fields.insert(QStringLiteral("level"), level);
    if (!metric.isEmpty())
        fields.insert(QStringLiteral("metric"), metric);
    if (hasValue)
        fields.insert(QStringLiteral("value"), value);
    if (hasThreshold)
        fields.insert(QStringLiteral("threshold"), threshold);
    if (!msg.isEmpty())
        fields.insert(QStringLiteral("msg"), msg);
    sendLine(Protocol::makeEvent(m_profile.deviceId, ++m_eventSeq,
                                 QDateTime::currentSecsSinceEpoch(), fields));
}

void NodeSim::evalThresholdEvent(const QString &metric, double value, double high, double hyst,
                                 double critMargin, bool &activeFlag)
{
    if (!activeFlag && value > high) {
        activeFlag = true;
        const QString unit = metricUnitText(metric);
        const QString level = value >= high + critMargin ? QStringLiteral("critical")
                                                         : QStringLiteral("warning");
        const QString msg = QStringLiteral("%1 %2 %3 超过上限 %4 %5（设备上报）")
                                .arg(metricName(metric), fmtNum(value), unit, fmtNum(high), unit);
        sendEventFrame(QStringLiteral("threshold"), QStringLiteral("active"), level, metric,
                       true, value, true, high, msg);
        setLastEvent(QStringLiteral("event threshold active：%1 %2 %3")
                         .arg(metricName(metric), fmtNum(value), unit));
        emit log(QStringLiteral("%1 → event threshold active %2 %3（上限 %4 %3）")
                     .arg(m_profile.deviceId, fmtNum(value), unit, fmtNum(high)));
    } else if (activeFlag && value <= high - hyst) {
        activeFlag = false;
        const QString unit = metricUnitText(metric);
        const QString msg = QStringLiteral("%1 %2 %3 回落至恢复阈值 %4 %5 以下（设备上报）")
                                .arg(metricName(metric), fmtNum(value), unit,
                                     fmtNum(high - hyst), unit);
        sendEventFrame(QStringLiteral("threshold"), QStringLiteral("cleared"),
                       QStringLiteral("warning"), metric, true, value, true, high, msg);
        setLastEvent(QStringLiteral("event threshold cleared：%1 %2 %3")
                         .arg(metricName(metric), fmtNum(value), unit));
        emit log(QStringLiteral("%1 → event threshold cleared %2 %3（恢复阈值 %4 %3）")
                     .arg(m_profile.deviceId, fmtNum(value), unit, fmtNum(high - hyst)));
    }
}

void NodeSim::setSensorFault(bool on)
{
    if (m_sensorFault == on)
        return;
    if (m_linkState != LinkState::Connected) {
        emit log(QStringLiteral("%1 当前未连接，传感器故障事件未发送").arg(m_profile.deviceId));
        return;
    }
    m_sensorFault = on;
    if (on) {
        sendEventFrame(QStringLiteral("sensor_fault"), QStringLiteral("active"),
                       QStringLiteral("critical"), QString(), false, 0.0, false, 0.0,
                       QStringLiteral("温度传感器读数异常（故障注入）"));
        setLastEvent(QStringLiteral("event sensor_fault active：传感器故障（注入）"));
        emit log(QStringLiteral("%1 → event sensor_fault active（critical）")
                     .arg(m_profile.deviceId));
    } else {
        sendEventFrame(QStringLiteral("sensor_fault"), QStringLiteral("cleared"),
                       QStringLiteral("warning"), QString(), false, 0.0, false, 0.0,
                       QStringLiteral("温度传感器读数恢复正常（故障注入解除）"));
        setLastEvent(QStringLiteral("event sensor_fault cleared：传感器恢复"));
        emit log(QStringLiteral("%1 → event sensor_fault cleared").arg(m_profile.deviceId));
    }
    emit updated();
}

void NodeSim::onSendHeartbeat()
{
    if (m_linkState != LinkState::Connected || m_pauseHeartbeat)
        return;
    ++m_hbSeq;
    sendLine(Protocol::makeHeartbeat(m_profile.deviceId, m_hbSeq,
                                     QDateTime::currentSecsSinceEpoch()));
}

void NodeSim::onPeriodicDrop()
{
    if (m_linkState != LinkState::Connected)
        return;
    setLastEvent(QStringLiteral("周期断线演练（每 %1 s 一次）").arg(m_profile.dropEverySec));
    emit log(QStringLiteral("%1 周期断线演练：主动断开连接").arg(m_profile.deviceId));
    if (m_socket)
        m_socket->abort();
}

void NodeSim::injectBadJson()
{
    m_badJsonOnce = true;
    emit log(QStringLiteral("%1 下一次上报将发送非法 JSON").arg(m_profile.deviceId));
}

void NodeSim::injectHalfPacket()
{
    m_halfPacketOnce = true;
    emit log(QStringLiteral("%1 下一次上报将拆成半包发送").arg(m_profile.deviceId));
}

void NodeSim::duplicateSeqNext()
{
    m_dupSeqOnce = true;
    emit log(QStringLiteral("%1 下一次上报将复用上一个 seq").arg(m_profile.deviceId));
}

void NodeSim::dropNow()
{
    if (!m_socket || m_socket->state() != QAbstractSocket::ConnectedState) {
        emit log(QStringLiteral("%1 当前未连接，无法断线").arg(m_profile.deviceId));
        return;
    }
    setLastEvent(QStringLiteral("手动断线（故障注入）"));
    emit log(QStringLiteral("%1 手动断线").arg(m_profile.deviceId));
    m_socket->abort();
}

void NodeSim::injectIgnoreAck()
{
    m_ignoreAckOnce = true;
    emit log(QStringLiteral("%1 下一次收到的 cmd 将被忽略（不回 ack）").arg(m_profile.deviceId));
}

void NodeSim::setPauseTelemetry(bool on)
{
    if (m_pauseTelemetry == on)
        return;
    m_pauseTelemetry = on;
    setLastEvent(on ? QStringLiteral("遥测已暂停") : QStringLiteral("遥测已恢复"));
    emit log(QStringLiteral("%1 %2遥测上报").arg(m_profile.deviceId,
                                                on ? QStringLiteral("暂停") : QStringLiteral("恢复")));
    emit updated();
}

void NodeSim::setPauseHeartbeat(bool on)
{
    if (m_pauseHeartbeat == on)
        return;
    m_pauseHeartbeat = on;
    setLastEvent(on ? QStringLiteral("心跳已暂停") : QStringLiteral("心跳已恢复"));
    emit log(QStringLiteral("%1 %2心跳").arg(m_profile.deviceId,
                                          on ? QStringLiteral("暂停") : QStringLiteral("恢复")));
    emit updated();
}
