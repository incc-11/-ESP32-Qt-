#include "qualitystats.h"

#include <QDateTime>
#include <QStringList>

#include <algorithm>

namespace {
const char kReasonHeartbeatTimeout[] = "心跳超时";
}

QualityStats::QualityStats(QObject *parent)
    : QObject(parent)
{
    reset();
}

void QualityStats::reset(qint64 nowMs)
{
    const qint64 now = nowMs > 0 ? nowMs : QDateTime::currentMSecsSinceEpoch();
    // 重置只清零计数，当前仍在线（已 hello 且未离线）的设备保留在线状态：
    // 它们不会重新发 hello，若直接清掉设备表会被误显示为离线
    QStringList onlineIds;
    for (auto it = m_devices.constBegin(); it != m_devices.constEnd(); ++it) {
        if (it.value().online)
            onlineIds.append(it.key());
    }

    m_totals = QualityTotals();
    m_totals.startMs = now;
    m_devices.clear();
    m_rxWindow.clear();
    m_txWindow.clear();
    m_lastPruneMs = 0;

    for (const QString &id : onlineIds) {
        DeviceQuality d;
        d.deviceId = id;
        d.online = true;
        d.firstSeenMs = now;
        d.lastActiveMs = now;
        d.onlineSinceMs = now;
        m_devices.insert(id, d);
    }
}

DeviceQuality &QualityStats::ensure(const QString &deviceId)
{
    auto it = m_devices.find(deviceId);
    if (it == m_devices.end()) {
        DeviceQuality d;
        d.deviceId = deviceId;
        it = m_devices.insert(deviceId, d);
    }
    return it.value();
}

void QualityStats::addWindow(QQueue<Sample> &q, int bytes, qint64 nowMs) const
{
    Sample s;
    s.ms = nowMs;
    s.bytes = bytes;
    q.enqueue(s);
    // 队列尾部是最新的：从头部丢掉滑出窗口的样本，限制队列长度防止长时间运行内存增长
    const qint64 cutoff = nowMs - kRateWindowMs;
    while (!q.isEmpty() && (q.head().ms < cutoff || q.size() > 20000))
        q.dequeue();
}

DeviceQuality &QualityStats::noteRx(const QString &deviceId, int bytes, qint64 nowMs)
{
    DeviceQuality &d = ensure(deviceId);
    ++d.rxFrames;
    d.rxBytes += bytes;
    if (d.firstSeenMs <= 0)
        d.firstSeenMs = nowMs;
    d.lastActiveMs = nowMs;
    ++m_totals.rxFrames;
    m_totals.rxBytes += bytes;
    addWindow(m_rxWindow, bytes, nowMs);
    return d;
}

void QualityStats::recordHello(const QString &deviceId, int bytes)
{
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    DeviceQuality &d = noteRx(deviceId, bytes, now);
    ++d.sessions;
    ++m_totals.sessions;
    d.lastSeq = -1; // 新会话从 1 重新计数，不据此判丢包
}

void QualityStats::recordTelemetry(const QString &deviceId, qint64 seq, int bytes)
{
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    DeviceQuality &d = noteRx(deviceId, bytes, now);
    ++d.telemetry;
    ++m_totals.telemetry;

    if (seq >= 0) {
        if (d.lastSeq >= 0) {
            if (seq == d.lastSeq + 1) {
                // 正常连续
            } else if (seq == d.lastSeq) {
                ++d.seqDup;
                ++m_totals.seqDup;
            } else if (seq > d.lastSeq + 1) {
                const int gap = static_cast<int>(seq - d.lastSeq - 1);
                d.seqLost += gap;
                m_totals.seqLost += gap;
            } else {
                ++d.seqOutOfOrder;
                ++m_totals.seqOutOfOrder;
            }
        }
        if (seq > d.lastSeq)
            d.lastSeq = seq;
    }
}

void QualityStats::recordHeartbeat(const QString &deviceId, int bytes)
{
    DeviceQuality &d = noteRx(deviceId, bytes, QDateTime::currentMSecsSinceEpoch());
    ++d.heartbeat;
    ++m_totals.heartbeat;
}

void QualityStats::recordEvent(const QString &deviceId, int bytes)
{
    DeviceQuality &d = noteRx(deviceId, bytes, QDateTime::currentMSecsSinceEpoch());
    ++d.events;
    ++m_totals.events;
}

void QualityStats::recordAck(const QString &deviceId, int bytes)
{
    DeviceQuality &d = noteRx(deviceId, bytes, QDateTime::currentMSecsSinceEpoch());
    ++d.ackFrames;
    ++m_totals.ackFrames;
}

void QualityStats::recordOtherRx(const QString &deviceId, int bytes)
{
    DeviceQuality &d = noteRx(deviceId, bytes, QDateTime::currentMSecsSinceEpoch());
    ++d.otherRx;
}

void QualityStats::recordCommandTx(const QString &deviceId, int bytes)
{
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    DeviceQuality &d = ensure(deviceId);
    ++d.txFrames;
    d.txBytes += bytes;
    d.lastActiveMs = qMax(d.lastActiveMs, now);
    ++m_totals.txFrames;
    m_totals.txBytes += bytes;
    addWindow(m_txWindow, bytes, now);
}

void QualityStats::recordBadFrame(const QString &deviceId, int bytes)
{
    ++m_totals.badFrames;
    if (deviceId.isEmpty())
        return;
    ++ensure(deviceId).badFrames;
    Q_UNUSED(bytes)
}

void QualityStats::setOnline(const QString &deviceId, bool online, const QString &reason)
{
    if (deviceId.isEmpty())
        return;
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    DeviceQuality &d = ensure(deviceId);
    if (online) {
        if (!d.online) {
            d.online = true;
            d.onlineSinceMs = now;
        }
        return;
    }
    // 离线：只有在当前是在线状态才累计一次（避免重复 offline 事件多计）
    if (d.online) {
        d.online = false;
        d.onlineSinceMs = 0;
        ++d.offlineCount;
        ++m_totals.offlineCount;
        if (reason.contains(QString::fromUtf8(kReasonHeartbeatTimeout))) {
            ++d.timeoutOffline;
            ++m_totals.timeoutOffline;
        }
    }
}

void QualityStats::recordRtt(const QString &deviceId, int ms)
{
    if (deviceId.isEmpty() || ms < 0)
        return;
    DeviceQuality &d = ensure(deviceId);
    ++d.rttCount;
    d.rttSumMs += ms;
    d.rttLastMs = ms;
    if (ms > d.rttMaxMs)
        d.rttMaxMs = ms;

    ++m_totals.rttCount;
    m_totals.rttSumMs += ms;
    m_totals.rttLastMs = ms;
    if (ms > m_totals.rttMaxMs)
        m_totals.rttMaxMs = ms;
}

QVector<DeviceQuality> QualityStats::devices() const
{
    QVector<DeviceQuality> rows;
    rows.reserve(m_devices.size());
    for (auto it = m_devices.constBegin(); it != m_devices.constEnd(); ++it)
        rows.append(it.value());
    std::sort(rows.begin(), rows.end(), [](const DeviceQuality &a, const DeviceQuality &b) {
        return a.deviceId < b.deviceId;
    });
    return rows;
}

DeviceQuality QualityStats::device(const QString &deviceId) const
{
    return m_devices.value(deviceId);
}

double QualityStats::windowSec(const QualityTotals &t, qint64 nowMs)
{
    double sec = t.startMs > 0 ? static_cast<double>(nowMs - t.startMs) / 1000.0 : 0.0;
    if (sec < 1.0)
        sec = 1.0;
    if (sec > kRateWindowMs / 1000.0)
        sec = kRateWindowMs / 1000.0;
    return sec;
}

double QualityStats::ratePerSec(const QQueue<Sample> &q, bool bytes, qint64 nowMs) const
{
    const qint64 cutoff = nowMs - kRateWindowMs;
    double sum = 0.0;
    for (int i = 0; i < q.size(); ++i) {
        const Sample &s = q.at(i);
        if (s.ms < cutoff)
            continue;
        sum += bytes ? s.bytes : 1;
    }
    return sum / windowSec(m_totals, nowMs);
}

double QualityStats::rxFramesPerSec(qint64 nowMs) const
{
    return ratePerSec(m_rxWindow, false, nowMs);
}

double QualityStats::txFramesPerSec(qint64 nowMs) const
{
    return ratePerSec(m_txWindow, false, nowMs);
}

double QualityStats::rxBytesPerSec(qint64 nowMs) const
{
    return ratePerSec(m_rxWindow, true, nowMs);
}

double QualityStats::txBytesPerSec(qint64 nowMs) const
{
    return ratePerSec(m_txWindow, true, nowMs);
}

QString QualityStats::formatBytes(qint64 bytes)
{
    if (bytes < 1024)
        return QStringLiteral("%1 B").arg(bytes);
    if (bytes < 1024 * 1024)
        return QStringLiteral("%1 KB").arg(static_cast<double>(bytes) / 1024.0, 0, 'f', 1);
    return QStringLiteral("%1 MB").arg(static_cast<double>(bytes) / (1024.0 * 1024.0), 0, 'f', 2);
}

QString QualityStats::formatPercent(double ratio)
{
    return QStringLiteral("%1%").arg(ratio * 100.0, 0, 'f', 1);
}
