#ifndef ALARMMANAGER_H
#define ALARMMANAGER_H

#include <QHash>
#include <QObject>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QVector>

#include "core/types.h"

// 告警规则与生命周期管理（步骤8，主线程）：
//   1) 本地规则通道（source="rule"）：对每条 telemetry 的 temp/humi/co2 与设备阈值比较，
//      超过上限触发、回落到“上限 − 回差”以下才恢复（迟滞，防止在阈值附近抖动刷屏）；
//      严重级别：超过“上限 + 严重余量”升为 Critical（活动期间只会升级不会降级）
//   2) 设备事件通道（source="device"）：设备主动上报 event：
//        - event=threshold：阈值越限/恢复。若同一设备同一指标本地规则已建单，只记日志不重复建单（双通道去重）；
//        - event=sensor_fault 等：设备故障/恢复事件，各自独立建单
//   3) 生命周期：Active（活动未确认）-> Acknowledged（人工确认，仍活动）-> Cleared（已恢复）；
//      确认不改变活动状态，恢复只由数值回落或设备 cleared 事件触发
//   4) 阈值来源：默认 35 ℃ / 80 % / 1000 ppm；设备控制页 set_threshold 收到 ack ok 后调用 applyThresholds 同步
class AlarmManager : public QObject
{
    Q_OBJECT
public:
    struct Thresholds {
        double tempHigh = 35.0;   // 温度上限 ℃
        double humiHigh = 80.0;   // 湿度上限 %
        double co2High  = 1000.0; // CO₂ 上限 ppm
    };

    explicit AlarmManager(QObject *parent = nullptr);

    // ---- 规则常量与格式化（界面、日志、文档共用一份口径）----
    static QString metricTitle(const QString &metric);       // temp→温度 / humi→湿度 / co2→CO₂
    static QString metricUnit(const QString &metric);        // ℃ / % / ppm
    static int     metricDecimals(const QString &metric);    // 1 / 1 / 0
    static double  hysteresisFor(const QString &metric);     // 0.5 ℃ / 2.0 % / 50 ppm
    static double  criticalMarginFor(const QString &metric); // 3.0 ℃ / 8.0 % / 300 ppm
    static QString formatValue(const QString &metric, double value, bool hasValue);
    static QString valueWithUnit(const QString &metric, double value);
    static QString stateText(AlarmState state);
    static QString severityText(AlarmSeverity severity);
    static QString sourceText(const QString &source);
    static QString formatDuration(qint64 ms);

    static const int kMaxAlarms = 2000;        // 内存/界面最多保留多少条（最新在前）
    static const int kDefaultLoadLimit = 2000; // 启动时从 SQLite 载入的历史条数

    // ---- 输入（主窗口转发）----
    void evaluateTelemetry(const TelemetryRecord &rec);
    void ingestDeviceEvent(const DeviceEvent &ev);
    void applyThresholds(const QString &deviceId, double tempHigh, double humiHigh, double co2High);
    Thresholds thresholdsOf(const QString &deviceId) const;
    void setDeviceOnline(const QString &deviceId, bool online, const QString &reason = QString());

    // ---- 人工确认 ----
    bool acknowledge(const QString &alarmId); // 仅 Active 可确认；成功返回 true
    int  acknowledgeAll();                    // 确认全部未确认的活动告警，返回条数

    // ---- 启动时从 SQLite 载入历史：上次会话遗留的活动告警自动置为已恢复（监控端重启）----
    void loadHistory(const QVector<AlarmRecord> &rows);

    // ---- 查询 ----
    const QVector<AlarmRecord> &alarms() const { return m_alarms; }
    AlarmRecord alarmById(const QString &alarmId) const;
    int activeCount() const { return m_activeCount; }
    int unackedCount() const { return m_unackedCount; }
    int clearedCount() const { return m_clearedCount; }
    int totalCount() const { return m_alarms.size(); }
    QStringList deviceIds() const;

signals:
    void alarmTriggered(const AlarmRecord &rec);     // 新告警产生（界面插入行 + 写日志）
    void alarmUpdated(const AlarmRecord &rec);       // 活动期间数值/峰值/级别变化，或确认/恢复（界面原位刷新）
    void alarmAcknowledged(const AlarmRecord &rec);  // 人工确认（写日志）
    void alarmRecovered(const AlarmRecord &rec);     // 恢复（写日志）
    void alarmPersist(const AlarmRecord &rec);       // 需要落库（触发 / 确认 / 恢复 / 重启清理）
    void countsChanged(int active, int unacked, int cleared);
    void thresholdsChanged(const QString &deviceId);
    void historyLoaded(int total, int closedStale);
    void note(const QString &text);                  // 去重/离线/阈值更新等说明，写到通信日志

private:
    static QString ruleKey(const QString &deviceId, const QString &metric);
    static QString deviceThresholdKey(const QString &deviceId, const QString &metric);
    static QString deviceEventKey(const QString &deviceId, const QString &event);
    static QString normalizeMetric(const QString &metric);

    int  indexOf(const QString &alarmId) const;
    QString allocAlarmId();
    void ensureDevice(const QString &deviceId);
    void evaluateMetric(const TelemetryRecord &rec, const QString &metric, double value);
    void handleThresholdEvent(const DeviceEvent &ev, const QString &metric, qint64 now);
    void handleGenericEvent(const DeviceEvent &ev, qint64 now);
    void recoverRecord(int idx, qint64 now, const QString &message);
    void trimOldest();
    void recalcCounts();
    void emitCountsIfChanged();

    QVector<AlarmRecord> m_alarms;           // 最新在前（按 startedMs 降序维护）
    QHash<QString, Thresholds> m_thresholds; // 设备级阈值（仅 ack 成功或显式设置过的设备）
    QHash<QString, QString> m_activeKeys;    // 活动通道键 -> alarmId
                                             //   "rule|device|metric" / "dev|device|metric" / "evt|device|event"
    QSet<QString> m_knownDevices;            // 见过遥测/事件/历史告警的设备（筛选下拉用）
    QHash<QString, bool> m_online;
    quint64 m_nextNum = 0;
    bool m_historyLoaded = false;

    int m_activeCount = 0;
    int m_unackedCount = 0;
    int m_clearedCount = 0;
    int m_lastActive = -1;
    int m_lastUnacked = -1;
    int m_lastCleared = -1;
};

#endif // ALARMMANAGER_H
