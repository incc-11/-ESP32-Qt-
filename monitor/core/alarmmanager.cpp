#include "alarmmanager.h"

#include <QDateTime>
#include <QStringList>
#include <QtGlobal>

#include <algorithm>

namespace {

const char *kSourceRule   = "rule";
const char *kSourceDevice = "device";

bool sameDouble(double a, double b)
{
    return qAbs(a - b) < 1e-9;
}

} // namespace

AlarmManager::AlarmManager(QObject *parent)
    : QObject(parent)
{
    qRegisterMetaType<AlarmRecord>("AlarmRecord");
    qRegisterMetaType<QVector<AlarmRecord>>("QVector<AlarmRecord>");
    qRegisterMetaType<AlarmSeverity>("AlarmSeverity");
    qRegisterMetaType<AlarmState>("AlarmState");
}

// ---------------- 规则常量与格式化 ----------------

QString AlarmManager::metricTitle(const QString &metric)
{
    if (metric == QLatin1String("temp"))
        return QStringLiteral("温度");
    if (metric == QLatin1String("humi"))
        return QStringLiteral("湿度");
    if (metric == QLatin1String("co2"))
        return QStringLiteral("CO₂");
    return QString();
}

QString AlarmManager::metricUnit(const QString &metric)
{
    if (metric == QLatin1String("temp"))
        return QStringLiteral("℃");
    if (metric == QLatin1String("humi"))
        return QStringLiteral("%");
    if (metric == QLatin1String("co2"))
        return QStringLiteral("ppm");
    return QString();
}

int AlarmManager::metricDecimals(const QString &metric)
{
    if (metric == QLatin1String("temp") || metric == QLatin1String("humi"))
        return 1;
    if (metric == QLatin1String("co2"))
        return 0;
    return 1;
}

double AlarmManager::hysteresisFor(const QString &metric)
{
    if (metric == QLatin1String("temp"))
        return 0.5;
    if (metric == QLatin1String("humi"))
        return 2.0;
    if (metric == QLatin1String("co2"))
        return 50.0;
    return 0.0;
}

double AlarmManager::criticalMarginFor(const QString &metric)
{
    if (metric == QLatin1String("temp"))
        return 3.0;
    if (metric == QLatin1String("humi"))
        return 8.0;
    if (metric == QLatin1String("co2"))
        return 300.0;
    return 0.0;
}

QString AlarmManager::valueWithUnit(const QString &metric, double value)
{
    const QString num = QString::number(value, 'f', metricDecimals(metric));
    const QString unit = metricUnit(metric);
    return unit.isEmpty() ? num : QStringLiteral("%1 %2").arg(num, unit);
}

QString AlarmManager::formatValue(const QString &metric, double value, bool hasValue)
{
    return hasValue ? valueWithUnit(metric, value) : QStringLiteral("—");
}

QString AlarmManager::stateText(AlarmState state)
{
    switch (state) {
    case AlarmState::Active:       return QStringLiteral("活动");
    case AlarmState::Acknowledged: return QStringLiteral("已确认");
    case AlarmState::Cleared:      return QStringLiteral("已恢复");
    }
    return QString();
}

QString AlarmManager::severityText(AlarmSeverity severity)
{
    switch (severity) {
    case AlarmSeverity::Warning:  return QStringLiteral("警告");
    case AlarmSeverity::Critical: return QStringLiteral("严重");
    }
    return QString();
}

QString AlarmManager::sourceText(const QString &source)
{
    if (source == QLatin1String(kSourceRule))
        return QStringLiteral("规则判定");
    if (source == QLatin1String(kSourceDevice))
        return QStringLiteral("设备上报");
    return source;
}

QString AlarmManager::formatDuration(qint64 ms)
{
    if (ms < 0)
        ms = 0;
    if (ms < 1000)
        return QStringLiteral("%1 ms").arg(ms);
    if (ms < 60000)
        return QStringLiteral("%1 s").arg(ms / 1000.0, 0, 'f', 1);
    const qint64 totalSec = ms / 1000;
    const qint64 minutes = totalSec / 60;
    const qint64 seconds = totalSec % 60;
    return QStringLiteral("%1 分 %2 秒").arg(minutes).arg(seconds, 2, 10, QLatin1Char('0'));
}

// ---------------- 键与内部工具 ----------------

QString AlarmManager::normalizeMetric(const QString &metric)
{
    const QString m = metric.trimmed().toLower();
    if (m == QLatin1String("temp") || m == QLatin1String("humi") || m == QLatin1String("co2"))
        return m;
    return QString();
}

QString AlarmManager::ruleKey(const QString &deviceId, const QString &metric)
{
    return QStringLiteral("rule|%1|%2").arg(deviceId, metric);
}

QString AlarmManager::deviceThresholdKey(const QString &deviceId, const QString &metric)
{
    return QStringLiteral("dev|%1|%2").arg(deviceId, metric);
}

QString AlarmManager::deviceEventKey(const QString &deviceId, const QString &event)
{
    return QStringLiteral("evt|%1|%2").arg(deviceId, event);
}

int AlarmManager::indexOf(const QString &alarmId) const
{
    for (int i = 0; i < m_alarms.size(); ++i) {
        if (m_alarms.at(i).alarmId == alarmId)
            return i;
    }
    return -1;
}

AlarmRecord AlarmManager::alarmById(const QString &alarmId) const
{
    const int idx = indexOf(alarmId);
    return idx >= 0 ? m_alarms.at(idx) : AlarmRecord();
}

QString AlarmManager::allocAlarmId()
{
    for (;;) {
        const QString id = QStringLiteral("alm-%1")
                               .arg(++m_nextNum, 4, 10, QLatin1Char('0'));
        if (indexOf(id) < 0)
            return id;
    }
}

void AlarmManager::ensureDevice(const QString &deviceId)
{
    if (!deviceId.isEmpty())
        m_knownDevices.insert(deviceId);
}

QStringList AlarmManager::deviceIds() const
{
    QStringList ids = m_knownDevices.values();
    ids.sort();
    return ids;
}

AlarmManager::Thresholds AlarmManager::thresholdsOf(const QString &deviceId) const
{
    const auto it = m_thresholds.constFind(deviceId);
    if (it != m_thresholds.constEnd())
        return it.value();
    return Thresholds(); // 默认 35 ℃ / 80 % / 1000 ppm
}

void AlarmManager::trimOldest()
{
    while (m_alarms.size() > kMaxAlarms) {
        const QString id = m_alarms.last().alarmId;
        m_alarms.removeLast();
        // 被裁掉的多半是已恢复的历史；万一是活动告警，把活动键一并清掉，避免后续匹配不到行
        for (auto it = m_activeKeys.begin(); it != m_activeKeys.end();) {
            if (it.value() == id)
                it = m_activeKeys.erase(it);
            else
                ++it;
        }
    }
}

void AlarmManager::recalcCounts()
{
    int active = 0;
    int unacked = 0;
    int cleared = 0;
    for (const AlarmRecord &a : m_alarms) {
        if (a.state == AlarmState::Cleared) {
            ++cleared;
        } else {
            ++active;
            if (a.state == AlarmState::Active)
                ++unacked;
        }
    }
    m_activeCount = active;
    m_unackedCount = unacked;
    m_clearedCount = cleared;
}

void AlarmManager::emitCountsIfChanged()
{
    if (m_activeCount == m_lastActive && m_unackedCount == m_lastUnacked
        && m_clearedCount == m_lastCleared) {
        return;
    }
    m_lastActive = m_activeCount;
    m_lastUnacked = m_unackedCount;
    m_lastCleared = m_clearedCount;
    emit countsChanged(m_activeCount, m_unackedCount, m_clearedCount);
}

void AlarmManager::recoverRecord(int idx, qint64 now, const QString &message)
{
    if (idx < 0 || idx >= m_alarms.size())
        return;
    AlarmRecord &a = m_alarms[idx];
    a.state = AlarmState::Cleared;
    a.endedMs = now;
    a.updatedMs = now;
    if (!message.isEmpty())
        a.message = message;
    emit alarmUpdated(a);
    emit alarmRecovered(a);
    emit alarmPersist(a);
    recalcCounts();
    emitCountsIfChanged();
}

// ---------------- 遥测评估（本地规则）----------------

void AlarmManager::evaluateTelemetry(const TelemetryRecord &rec)
{
    if (rec.deviceId.isEmpty())
        return;
    ensureDevice(rec.deviceId);

    static const QString kMetrics[] = {QStringLiteral("temp"), QStringLiteral("humi"),
                                       QStringLiteral("co2")};
    for (const QString &metric : kMetrics) {
        const QJsonValue v = rec.payload.value(metric);
        if (v.isDouble()) // 缺失/非数值的指标不参与评估（与入库 NULL 语义一致）
            evaluateMetric(rec, metric, v.toDouble());
    }
}

void AlarmManager::evaluateMetric(const TelemetryRecord &rec, const QString &metric, double value)
{
    const qint64 now = rec.recvMs > 0 ? rec.recvMs : QDateTime::currentMSecsSinceEpoch();
    const Thresholds th = thresholdsOf(rec.deviceId);
    double high = th.co2High;
    if (metric == QLatin1String("temp"))
        high = th.tempHigh;
    else if (metric == QLatin1String("humi"))
        high = th.humiHigh;

    const double hyst = hysteresisFor(metric);
    const double critMargin = criticalMarginFor(metric);
    const double recoverBelow = high - hyst;

    const QString rkey = ruleKey(rec.deviceId, metric);
    const auto it = m_activeKeys.constFind(rkey);
    if (it != m_activeKeys.constEnd()) {
        const int idx = indexOf(it.value());
        if (idx >= 0) {
            AlarmRecord &a = m_alarms[idx];
            a.value = value;
            a.hasValue = true;
            if (value > a.peak)
                a.peak = value;
            a.updatedMs = now;
            a.samples += 1;
            if (!sameDouble(a.threshold, high)) {
                a.threshold = high;
                a.hasThreshold = true;
            }
            if (a.severity == AlarmSeverity::Warning && value >= high + critMargin)
                a.severity = AlarmSeverity::Critical;

            if (value <= recoverBelow) {
                const QString msg = QStringLiteral(
                    "%1 %2 已回落到恢复阈值 %3 以下（回差 %4），自动恢复")
                    .arg(metricTitle(metric), valueWithUnit(metric, value),
                         valueWithUnit(metric, recoverBelow), valueWithUnit(metric, hyst));
                m_activeKeys.remove(rkey);
                recoverRecord(idx, now, msg);
            } else {
                emit alarmUpdated(a);
            }
            return;
        }
        m_activeKeys.remove(rkey); // 行被裁剪掉了：清掉悬空映射后按新告警处理
    }

    if (value > high) {
        AlarmRecord a;
        a.alarmId = allocAlarmId();
        a.deviceId = rec.deviceId;
        a.metric = metric;
        a.title = metricTitle(metric) + QStringLiteral("超限");
        a.source = QString::fromLatin1(kSourceRule);
        a.severity = (value >= high + critMargin) ? AlarmSeverity::Critical
                                                  : AlarmSeverity::Warning;
        a.state = AlarmState::Active;
        a.value = value;
        a.peak = value;
        a.hasValue = true;
        a.threshold = high;
        a.hasThreshold = true;
        a.startedMs = now;
        a.updatedMs = now;
        a.samples = 1;
        a.message = QStringLiteral("%1 %2 > 上限 %3（回差 %4，≤ %5 恢复）")
                        .arg(metricTitle(metric), valueWithUnit(metric, value),
                             valueWithUnit(metric, high), valueWithUnit(metric, hyst),
                             valueWithUnit(metric, recoverBelow));

        m_alarms.prepend(a);
        trimOldest();
        m_activeKeys.insert(rkey, a.alarmId);
        emit alarmTriggered(a);
        emit alarmPersist(a);
        recalcCounts();
        emitCountsIfChanged();
    }
}

// ---------------- 设备事件 ----------------

void AlarmManager::ingestDeviceEvent(const DeviceEvent &ev)
{
    if (ev.deviceId.isEmpty() || ev.event.isEmpty())
        return;
    ensureDevice(ev.deviceId);
    const qint64 now = QDateTime::currentMSecsSinceEpoch();

    if (ev.event == QLatin1String("threshold")) {
        const QString metric = normalizeMetric(ev.metric);
        if (metric.isEmpty()) {
            emit note(QStringLiteral("设备 %1 上报 threshold 事件但缺少合法 metric，已忽略")
                          .arg(ev.deviceId));
            return;
        }
        handleThresholdEvent(ev, metric, now);
        return;
    }
    handleGenericEvent(ev, now);
}

void AlarmManager::handleThresholdEvent(const DeviceEvent &ev, const QString &metric, qint64 now)
{
    const QString rkey = ruleKey(ev.deviceId, metric);
    const QString dkey = deviceThresholdKey(ev.deviceId, metric);
    const QString existingId = m_activeKeys.value(dkey);
    const int existingIdx = existingId.isEmpty() ? -1 : indexOf(existingId);

    if (ev.state == QLatin1String("active")) {
        // 双通道去重：本地规则已经在告警时，设备上报只作为佐证写日志，不重复建单
        if (m_activeKeys.contains(rkey)) {
            emit note(QStringLiteral("设备 %1 上报 %2 越限与本地规则一致（沿用规则告警，不重复建单）")
                          .arg(ev.deviceId, metricTitle(metric)));
            return;
        }
        if (existingIdx >= 0) {
            AlarmRecord &a = m_alarms[existingIdx];
            if (ev.hasValue) {
                a.value = ev.value;
                a.hasValue = true;
                if (ev.value > a.peak)
                    a.peak = ev.value;
            }
            if (ev.hasThreshold) {
                a.threshold = ev.threshold;
                a.hasThreshold = true;
            }
            if (ev.level == QLatin1String("critical"))
                a.severity = AlarmSeverity::Critical;
            if (!ev.message.isEmpty())
                a.message = ev.message;
            a.updatedMs = now;
            a.samples += 1;
            emit alarmUpdated(a);
            return;
        }
        AlarmRecord a;
        a.alarmId = allocAlarmId();
        a.deviceId = ev.deviceId;
        a.metric = metric;
        a.title = metricTitle(metric) + QStringLiteral("超限");
        a.source = QString::fromLatin1(kSourceDevice);
        a.severity = (ev.level == QLatin1String("critical")) ? AlarmSeverity::Critical
                                                             : AlarmSeverity::Warning;
        a.state = AlarmState::Active;
        a.value = ev.value;
        a.hasValue = ev.hasValue;
        a.peak = ev.hasValue ? ev.value : 0.0;
        a.threshold = ev.threshold;
        a.hasThreshold = ev.hasThreshold;
        a.startedMs = now;
        a.updatedMs = now;
        a.samples = 1;
        a.message = ev.message.isEmpty()
                        ? QStringLiteral("%1 上报：%2 越限%3")
                              .arg(ev.deviceId, metricTitle(metric),
                                   ev.hasValue ? QStringLiteral("（%1）")
                                                     .arg(valueWithUnit(metric, ev.value))
                                               : QString())
                        : ev.message;
        m_alarms.prepend(a);
        trimOldest();
        m_activeKeys.insert(dkey, a.alarmId);
        emit alarmTriggered(a);
        emit alarmPersist(a);
        recalcCounts();
        emitCountsIfChanged();
        return;
    }

    // cleared：只有设备通道自己建的告警才由这里恢复；本地规则告警按迟滞自行恢复
    if (ev.state != QLatin1String("cleared"))
        return;
    if (existingIdx < 0) {
        if (!existingId.isEmpty())
            m_activeKeys.remove(dkey);
        return;
    }
    AlarmRecord &a = m_alarms[existingIdx];
    if (ev.hasValue) {
        a.value = ev.value;
        a.hasValue = true;
        if (ev.value > a.peak)
            a.peak = ev.value;
    }
    const QString msg = ev.message.isEmpty()
                            ? QStringLiteral("%1 恢复正常（设备上报）").arg(metricTitle(metric))
                            : ev.message;
    m_activeKeys.remove(dkey);
    recoverRecord(existingIdx, now, msg);
}

void AlarmManager::handleGenericEvent(const DeviceEvent &ev, qint64 now)
{
    const QString ekey = deviceEventKey(ev.deviceId, ev.event);
    const QString existingId = m_activeKeys.value(ekey);
    const int existingIdx = existingId.isEmpty() ? -1 : indexOf(existingId);

    if (ev.state == QLatin1String("active")) {
        if (existingIdx >= 0) {
            AlarmRecord &a = m_alarms[existingIdx];
            if (ev.hasValue) {
                a.value = ev.value;
                a.hasValue = true;
                if (ev.value > a.peak)
                    a.peak = ev.value;
            }
            if (ev.level == QLatin1String("critical"))
                a.severity = AlarmSeverity::Critical;
            if (!ev.message.isEmpty())
                a.message = ev.message;
            a.updatedMs = now;
            a.samples += 1;
            emit alarmUpdated(a);
            return;
        }

        QString title = ev.event;
        if (ev.event == QLatin1String("sensor_fault"))
            title = QStringLiteral("传感器故障");
        QString metric = normalizeMetric(ev.metric);
        if (metric.isEmpty())
            metric = QStringLiteral("device");

        AlarmRecord a;
        a.alarmId = allocAlarmId();
        a.deviceId = ev.deviceId;
        a.metric = metric;
        a.title = title;
        a.source = QString::fromLatin1(kSourceDevice);
        a.severity = (ev.level == QLatin1String("critical")) ? AlarmSeverity::Critical
                                                             : AlarmSeverity::Warning;
        a.state = AlarmState::Active;
        a.value = ev.value;
        a.hasValue = ev.hasValue;
        a.peak = ev.hasValue ? ev.value : 0.0;
        a.threshold = ev.threshold;
        a.hasThreshold = ev.hasThreshold;
        a.startedMs = now;
        a.updatedMs = now;
        a.samples = 1;
        a.message = ev.message.isEmpty()
                        ? QStringLiteral("%1 上报事件 %2（级别 %3）")
                              .arg(ev.deviceId, ev.event, ev.level)
                        : ev.message;
        m_alarms.prepend(a);
        trimOldest();
        m_activeKeys.insert(ekey, a.alarmId);
        emit alarmTriggered(a);
        emit alarmPersist(a);
        recalcCounts();
        emitCountsIfChanged();
        return;
    }

    if (ev.state != QLatin1String("cleared"))
        return;
    if (existingIdx < 0) {
        if (!existingId.isEmpty())
            m_activeKeys.remove(ekey);
        else
            emit note(QStringLiteral("设备 %1 上报事件 %2 已恢复，但当前没有对应的活动告警")
                          .arg(ev.deviceId, ev.event));
        return;
    }
    AlarmRecord &a = m_alarms[existingIdx];
    if (ev.hasValue) {
        a.value = ev.value;
        a.hasValue = true;
        if (ev.value > a.peak)
            a.peak = ev.value;
    }
    const QString msg = ev.message.isEmpty()
                            ? QStringLiteral("设备上报事件 %1 已恢复").arg(ev.event)
                            : ev.message;
    m_activeKeys.remove(ekey);
    recoverRecord(existingIdx, now, msg);
}

// ---------------- 阈值 / 在线状态 ----------------

void AlarmManager::applyThresholds(const QString &deviceId, double tempHigh, double humiHigh,
                                   double co2High)
{
    if (deviceId.isEmpty())
        return;
    const Thresholds old = thresholdsOf(deviceId);
    Thresholds t;
    t.tempHigh = tempHigh;
    t.humiHigh = humiHigh;
    t.co2High = co2High;
    if (sameDouble(old.tempHigh, t.tempHigh) && sameDouble(old.humiHigh, t.humiHigh)
        && sameDouble(old.co2High, t.co2High)) {
        return;
    }
    m_thresholds.insert(deviceId, t);
    ensureDevice(deviceId);
    emit thresholdsChanged(deviceId);
    emit note(QStringLiteral("本地规则阈值更新 %1：温度 > %2 · 湿度 > %3 · CO₂ > %4（回差 %5 / %6 / %7）")
                  .arg(deviceId, valueWithUnit(QStringLiteral("temp"), t.tempHigh),
                       valueWithUnit(QStringLiteral("humi"), t.humiHigh),
                       valueWithUnit(QStringLiteral("co2"), t.co2High),
                       valueWithUnit(QStringLiteral("temp"), hysteresisFor(QStringLiteral("temp"))),
                       valueWithUnit(QStringLiteral("humi"), hysteresisFor(QStringLiteral("humi"))),
                       valueWithUnit(QStringLiteral("co2"), hysteresisFor(QStringLiteral("co2")))));
}

void AlarmManager::setDeviceOnline(const QString &deviceId, bool online, const QString &reason)
{
    if (deviceId.isEmpty())
        return;
    const bool known = m_online.contains(deviceId);
    const bool was = m_online.value(deviceId, false);
    m_online.insert(deviceId, online);
    ensureDevice(deviceId);
    if (online || (known && !was))
        return;

    int count = 0;
    for (const AlarmRecord &a : m_alarms) {
        if (a.deviceId == deviceId && a.state != AlarmState::Cleared)
            ++count;
    }
    if (count > 0) {
        emit note(QStringLiteral("设备 %1 离线%2，仍有 %3 条活动告警保持跟踪（重新上线后按阈值/事件恢复）")
                      .arg(deviceId, reason.isEmpty() ? QString() : QStringLiteral("（%1）").arg(reason))
                      .arg(count));
    }
}

// ---------------- 人 工 确 认 ----------------

bool AlarmManager::acknowledge(const QString &alarmId)
{
    const int idx = indexOf(alarmId);
    if (idx < 0)
        return false;
    AlarmRecord &a = m_alarms[idx];
    if (a.state != AlarmState::Active)
        return false; // 已确认或已恢复不需要再次确认

    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    a.state = AlarmState::Acknowledged;
    a.ackedMs = now;
    a.updatedMs = now;
    emit alarmUpdated(a);
    emit alarmAcknowledged(a);
    emit alarmPersist(a);
    recalcCounts();
    emitCountsIfChanged();
    return true;
}

int AlarmManager::acknowledgeAll()
{
    QStringList ids;
    for (const AlarmRecord &a : m_alarms) {
        if (a.state == AlarmState::Active)
            ids << a.alarmId;
    }
    int done = 0;
    for (const QString &id : ids) {
        if (acknowledge(id))
            ++done;
    }
    return done;
}

// ---------------- 历史载入 ----------------

void AlarmManager::loadHistory(const QVector<AlarmRecord> &rows)
{
    if (m_historyLoaded)
        return;
    m_historyLoaded = true;
    const qint64 now = QDateTime::currentMSecsSinceEpoch();

    // 本会话在开库完成前可能已产生告警：先保留，再合并 DB 历史，按 alarmId 去重
    QVector<AlarmRecord> merged = m_alarms;
    QSet<QString> seen;
    for (const AlarmRecord &a : merged)
        seen.insert(a.alarmId);

    int closedStale = 0;
    QVector<AlarmRecord> staleClosed;
    for (AlarmRecord a : rows) {
        // 恢复编号计数，保证新告警接续库内最大编号
        if (a.alarmId.startsWith(QLatin1String("alm-"))) {
            bool ok = false;
            const quint64 n = a.alarmId.mid(4).toULongLong(&ok);
            if (ok && n > m_nextNum)
                m_nextNum = n;
        }
        ensureDevice(a.deviceId);
        if (seen.contains(a.alarmId))
            continue;
        seen.insert(a.alarmId);

        if (a.state != AlarmState::Cleared) {
            // 上次监控端退出时仍未恢复的告警：本次启动自动关闭，避免历史里出现永远“活动”的告警
            a.state = AlarmState::Cleared;
            a.endedMs = now;
            a.updatedMs = now;
            a.message = a.message.isEmpty()
                            ? QStringLiteral("监控端重启，自动关闭")
                            : a.message + QStringLiteral("（监控端重启，自动关闭）");
            ++closedStale;
            staleClosed.append(a);
        }
        merged.append(a);
    }

    std::sort(merged.begin(), merged.end(), [](const AlarmRecord &a, const AlarmRecord &b) {
        if (a.startedMs != b.startedMs)
            return a.startedMs > b.startedMs;
        return a.alarmId > b.alarmId;
    });
    m_alarms = merged;
    trimOldest();
    recalcCounts();
    emit historyLoaded(m_alarms.size(), closedStale);
    emitCountsIfChanged();
    for (const AlarmRecord &a : staleClosed)
        emit alarmPersist(a);
}
