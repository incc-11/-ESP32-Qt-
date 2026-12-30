#include "deviceserver.h"
#include "devicesession.h"
#include "protocol.h"

#include <QDateTime>
#include <QHostAddress>
#include <QJsonArray>
#include <QJsonObject>
#include <QJsonValue>
#include <QTcpServer>

DeviceServer::DeviceServer(QObject *parent)
    : QObject(parent)
{
    qRegisterMetaType<DeviceState>("DeviceState");
    qRegisterMetaType<TelemetryRecord>("TelemetryRecord");
    qRegisterMetaType<DeviceEvent>("DeviceEvent");
}

DeviceServer::~DeviceServer() = default;

void DeviceServer::start(quint16 port)
{
    if (!m_server) {
        m_server = new QTcpServer(this);
        connect(m_server, &QTcpServer::newConnection, this, &DeviceServer::onNewConnection);
    }
    if (!m_registry) {
        m_registry = new DeviceRegistry(this);
        // 业务事件直接转发给界面层（跨线程自动排队）
        connect(m_registry, &DeviceRegistry::deviceOnline, this, &DeviceServer::deviceOnline);
        connect(m_registry, &DeviceRegistry::deviceOffline, this, &DeviceServer::deviceOffline);
        connect(m_registry, &DeviceRegistry::deviceUpdated, this, &DeviceServer::deviceUpdated);
        connect(m_registry, &DeviceRegistry::telemetryReceived, this, &DeviceServer::telemetryReceived);
        connect(m_registry, &DeviceRegistry::seqAnomaly, this, &DeviceServer::seqAnomaly);
        connect(m_registry, &DeviceRegistry::unknownDevice, this, &DeviceServer::unknownDevice);
        connect(m_registry, &DeviceRegistry::countsChanged, this, &DeviceServer::countsChanged);
    }

    if (m_server->isListening())
        m_server->close();
    if (!m_server->listen(QHostAddress::Any, port)) {
        emit listenFailed(m_server->errorString());
        return;
    }
    m_registry->start();
    emit listening(m_server->serverPort());
}

void DeviceServer::shutdown()
{
    if (m_registry)
        m_registry->stop();
    if (m_server)
        m_server->close();

    // 先断开信号再删会话，避免关闭过程中回调 onSessionClosed 改动 m_sessions
    for (DeviceSession *s : m_sessions)
        s->disconnect(this);
    qDeleteAll(m_sessions);
    m_sessions.clear();
    m_byId.clear();
}

void DeviceServer::sendCommand(const QString &cmdId, const QString &deviceId,
                               const QString &name, const QJsonObject &params)
{
    if (!m_byId.contains(deviceId)) {
        emit commandSendFailed(cmdId, deviceId, QStringLiteral("设备不在线或未注册"));
        return;
    }
    DeviceSession *session = m_byId.value(deviceId);
    if (!session) {
        emit commandSendFailed(cmdId, deviceId, QStringLiteral("设备不在线或未注册"));
        return;
    }
    const QByteArray frame = Protocol::makeCmd(cmdId, deviceId, name, params);
    if (!session->sendLine(frame)) {
        emit commandSendFailed(cmdId, deviceId, QStringLiteral("写入连接失败（可能已断开）"));
        return;
    }
    emit rawTxLine(session->peerName(), frame);
}

void DeviceServer::onNewConnection()
{
    while (QTcpSocket *socket = m_server->nextPendingConnection()) {
        DeviceSession *session = new DeviceSession(socket, this);
        m_sessions.append(session);

        connect(session, &DeviceSession::frameReceived, this,
                [this, session](const QByteArray &line) { onFrame(session, line); });
        connect(session, &DeviceSession::badFrame, this,
                [this, session](const QString &reason) { emit badFrame(session->peerName(), reason); });
        connect(session, &DeviceSession::closed, this,
                [this, session] { onSessionClosed(session); });

        emit peerConnected(session->peerName());
    }
}

void DeviceServer::onSessionClosed(DeviceSession *session)
{
    const QString peer = session->peerName();
    const QString id = session->deviceId();

    if (!id.isEmpty()) {
        if (m_byId.value(id) == session)
            m_byId.remove(id);
        m_registry->onSessionClosed(id, QStringLiteral("连接断开"));
    }

    emit peerDisconnected(peer);
    m_sessions.removeOne(session);
    session->deleteLater();
}

void DeviceServer::onFrame(DeviceSession *session, const QByteArray &line)
{
    const QString peer = session->peerName();
    emit rawLine(peer, line);

    const Protocol::ParseResult r = Protocol::parseLine(line);
    if (!r.ok) {
        emit badFrame(peer, r.error);
        return;
    }
    const Protocol::Frame &f = r.frame;

    // heartbeat / telemetry / ack / event 必须先 hello 绑定，且 device_id 与连接一致
    auto requireBound = [&]() -> bool {
        if (session->deviceId().isEmpty()) {
            emit badFrame(peer, QStringLiteral("设备未先发送 hello，已丢弃 %1 报文")
                                    .arg(Protocol::typeName(f.type)));
            return false;
        }
        if (session->deviceId() != f.deviceId) {
            emit badFrame(peer, QStringLiteral("device_id 与已注册连接不一致（连接=%1，报文=%2）")
                                    .arg(session->deviceId(), f.deviceId));
            return false;
        }
        return true;
    };

    switch (f.type) {
    case Protocol::MsgType::Hello: {
        if (!session->deviceId().isEmpty() && session->deviceId() != f.deviceId) {
            emit badFrame(peer, QStringLiteral("同一连接重复 hello 且 device_id 不一致（原 %1，新 %2）")
                                    .arg(session->deviceId(), f.deviceId));
            return;
        }
        // 同一 device_id 已有其它连接：新连接接管，旧连接关闭
        if (m_byId.contains(f.deviceId) && m_byId.value(f.deviceId) != session) {
            DeviceSession *old = m_byId.value(f.deviceId);
            const QString oldPeer = old->peerName(); // 关闭后 peerAddress 会被清空，先记下来
            m_byId.remove(f.deviceId);
            old->setDeviceId(QString()); // 解绑，旧连接断开时不再触发 offline
            m_registry->onSessionClosed(f.deviceId, QStringLiteral("被新连接替换"));
            old->closeSession();
            emit note(QStringLiteral("设备 %1 有新连接接入，旧连接 %2 已关闭")
                          .arg(f.deviceId, oldPeer));
        }

        QStringList sensors;
        const QJsonArray arr = f.root.value(QStringLiteral("sensors")).toArray();
        for (const QJsonValue &v : arr)
            sensors << v.toString();

        session->setDeviceId(f.deviceId);
        m_byId.insert(f.deviceId, session);
        m_registry->onHello(f.deviceId, peer, f.root.value(QStringLiteral("fw")).toString(), sensors);
        break;
    }
    case Protocol::MsgType::Heartbeat:
        if (requireBound())
            m_registry->onHeartbeat(f.deviceId);
        break;
    case Protocol::MsgType::Telemetry: {
        if (!requireBound())
            break;
        TelemetryRecord rec;
        rec.deviceId = f.deviceId;
        rec.seq = f.seq;
        rec.recvMs = QDateTime::currentMSecsSinceEpoch();
        rec.devTsSec = static_cast<qint64>(f.root.value(QStringLiteral("ts")).toDouble(0));
        rec.payload = f.root.value(QStringLiteral("payload")).toObject();
        m_registry->onTelemetry(f.deviceId, rec);
        break;
    }
    case Protocol::MsgType::Event: {
        if (!requireBound())
            break;
        const QJsonObject &o = f.root;
        DeviceEvent ev;
        ev.deviceId = f.deviceId;
        ev.event = o.value(QStringLiteral("event")).toString().trimmed();
        ev.state = o.value(QStringLiteral("state")).toString().trimmed().toLower();
        ev.level = o.value(QStringLiteral("level")).toString().trimmed().toLower();
        ev.metric = o.value(QStringLiteral("metric")).toString().trimmed().toLower();
        if (ev.event.isEmpty()) {
            emit badFrame(peer, QStringLiteral("event 报文缺少 event 字段"));
            break;
        }
        if (ev.state != QLatin1String("active") && ev.state != QLatin1String("cleared")) {
            emit badFrame(peer, QStringLiteral("event 的 state 只能是 active/cleared（实际 '%1'）")
                                    .arg(ev.state));
            break;
        }
        if (ev.level != QLatin1String("critical"))
            ev.level = QStringLiteral("warning"); // 缺省/未知级别按 warning
        const QJsonValue vv = o.value(QStringLiteral("value"));
        if (vv.isDouble()) {
            ev.value = vv.toDouble();
            ev.hasValue = true;
        }
        const QJsonValue tv = o.value(QStringLiteral("threshold"));
        if (tv.isDouble()) {
            ev.threshold = tv.toDouble();
            ev.hasThreshold = true;
        }
        ev.message = o.value(QStringLiteral("msg")).toString();
        ev.tsSec = static_cast<qint64>(o.value(QStringLiteral("ts")).toDouble(0));
        emit eventReceived(ev);
        break;
    }
    case Protocol::MsgType::Ack: {
        if (!requireBound())
            break;
        const QJsonObject &o = f.root;
        const QString cmdId = o.value(QStringLiteral("cmd_id")).toString();
        const QString status = o.value(QStringLiteral("status")).toString();
        if (status != QLatin1String("ok") && status != QLatin1String("error")) {
            emit badFrame(peer, QStringLiteral("ack 的 status 只能是 ok/error（实际 '%1'）").arg(status));
            break;
        }
        const bool ok = (status == QLatin1String("ok"));
        const int code = o.value(QStringLiteral("code")).toInt(ok ? 0 : -1);
        const QString msg = o.value(QStringLiteral("msg")).toString();
        const qint64 ts = static_cast<qint64>(o.value(QStringLiteral("ts")).toDouble(0));
        emit ackReceived(cmdId, f.deviceId, ok, code, msg, ts);
        break;
    }
    case Protocol::MsgType::Cmd:
        emit badFrame(peer, QStringLiteral("设备侧不应上送 cmd 报文（方向错误）"));
        break;
    default:
        break;
    }
}
