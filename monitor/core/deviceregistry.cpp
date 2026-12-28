#include "deviceregistry.h"

#include <QDateTime>

DeviceRegistry::DeviceRegistry(QObject *parent)
    : QObject(parent)
{
    qRegisterMetaType<DeviceState>("DeviceState");
    qRegisterMetaType<TelemetryRecord>("TelemetryRecord");
}

void DeviceRegistry::start()
{
    if (!m_scanTimer) {
        m_scanTimer = new QTimer(this);
        connect(m_scanTimer, &QTimer::timeout, this, &DeviceRegistry::onScan);
    }
    m_scanTimer->start(1000);
}

void DeviceRegistry::stop()
{
    if (m_scanTimer)
        m_scanTimer->stop();
}

void DeviceRegistry::emitCounts()
{
    emit countsChanged(m_onlineCount, m_devices.size());
}

void DeviceRegistry::emitUpdated(const DeviceState &st, bool force)
{
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (!force && now - m_lastUiEmit.value(st.deviceId, 0) < kUiUpdateIntervalMs)
        return;
    m_lastUiEmit.insert(st.deviceId, now);
    emit deviceUpdated(st);
}

bool DeviceRegistry::markOnline(DeviceState &st)
{
    if (st.online)
        return false;
    st.online = true;
    ++m_onlineCount;
    emit deviceOnline(st);
    emitCounts();
    return true;
}

void DeviceRegistry::onHello(const QString &deviceId, const QString &peer,
                             const QString &fw, const QStringList &sensors)
{
    const qint64 now = QDateTime::currentMSecsSinceEpoch();

    auto it = m_devices.find(deviceId);
    if (it == m_devices.end()) {
        DeviceState st;
        st.deviceId = deviceId;
        st.firstSeenMs = now;
        it = m_devices.insert(deviceId, st);
    }

    DeviceState &st = it.value();
    st.peer = peer;
    st.fw = fw;
    st.sensors = sensors;
    st.lastSeenMs = now;
    st.lastSeq = -1;          // 新会话的序号从头开始，不据此判丢包

    if (!markOnline(st)) {
        // 设备本来就在线（同一会话重复 hello 或重连已被接管）：固件/传感器/对端可能变了，强制刷新一次
        emitUpdated(st, true);
    }
}

void DeviceRegistry::onHeartbeat(const QString &deviceId)
{
    auto it = m_devices.find(deviceId);
    if (it == m_devices.end()) {
        emit unknownDevice(deviceId);
        return;
    }
    it->lastSeenMs = QDateTime::currentMSecsSinceEpoch();
    if (!markOnline(it.value()))
        emitUpdated(it.value(), false);
}

void DeviceRegistry::onTelemetry(const QString &deviceId, const TelemetryRecord &rec)
{
    auto it = m_devices.find(deviceId);
    if (it == m_devices.end()) {
        emit unknownDevice(deviceId);
        return;
    }

    DeviceState &st = it.value();
    st.lastSeenMs = QDateTime::currentMSecsSinceEpoch();
    const bool raised = markOnline(st); // 静默后收到遥测：先恢复在线

    // 序号连续性检查（仅 telemetry 参与丢包统计）
    if (rec.seq >= 0) {
        if (st.lastSeq >= 0) {
            if (rec.seq == st.lastSeq + 1) {
                // 正常连续
            } else if (rec.seq == st.lastSeq) {
                emit seqAnomaly(deviceId, QStringLiteral("重复"),
                                QStringLiteral("seq=%1 重复上报").arg(rec.seq));
            } else if (rec.seq > st.lastSeq + 1) {
                emit seqAnomaly(deviceId, QStringLiteral("跳变"),
                                QStringLiteral("期望 %1，实际 %2，可能丢失 %3 条")
                                    .arg(st.lastSeq + 1).arg(rec.seq)
                                    .arg(rec.seq - st.lastSeq - 1));
            } else {
                emit seqAnomaly(deviceId, QStringLiteral("乱序"),
                                QStringLiteral("上一条 %1，本条 %2").arg(st.lastSeq).arg(rec.seq));
            }
        }
        if (rec.seq > st.lastSeq)
            st.lastSeq = rec.seq;
    }

    emit telemetryReceived(rec);
    if (!raised)
        emitUpdated(st, false);
}

void DeviceRegistry::onSessionClosed(const QString &deviceId, const QString &reason)
{
    auto it = m_devices.find(deviceId);
    if (it == m_devices.end() || !it->online)
        return;

    it->online = false;
    --m_onlineCount;
    emit deviceOffline(deviceId, reason);
    emitCounts();
}

void DeviceRegistry::onScan()
{
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    bool changed = false;

    for (auto it = m_devices.begin(); it != m_devices.end(); ++it) {
        DeviceState &st = it.value();
        if (!st.online)
            continue;
        if (now - st.lastSeenMs > kHeartbeatTimeoutMs) {
            st.online = false;
            --m_onlineCount;
            changed = true;
            emit deviceOffline(st.deviceId,
                               QStringLiteral("心跳超时（%1 ms 内无任何有效报文）")
                                   .arg(kHeartbeatTimeoutMs));
        }
    }

    if (changed)
        emitCounts();
}
