#ifndef TELEMETRYSTORE_H
#define TELEMETRYSTORE_H

#include <QHash>
#include <QObject>
#include <QString>
#include <QVector>

#include "types.h"

// 指标索引：数组下标固定，避免各处按字符串查找
enum Metric {
    MetricTemp = 0,
    MetricHumi,
    MetricLight,
    MetricCo2,
    MetricCount
};

// 一条采样：从 TelemetryRecord.payload 中抽出 4 路指标
struct TelemetrySample {
    qint64 tMs = 0;                 // Qt 收到时刻（本地时钟），用作曲线横轴与时间窗过滤
    double value[MetricCount] = {0.0, 0.0, 0.0, 0.0};
    bool   valid[MetricCount] = {false, false, false, false}; // 该路指标存在且为数值
};

// 指标元信息（固定顺序：temp / humi / light / co2）
QString metricKey(int metric);      // "temp" / "humi" / "light" / "co2"
QString metricName(int metric);     // "温度" / "湿度" / "光照" / "CO₂"
QString metricUnit(int metric);     // "℃" / "%" / "lx" / "ppm"
QString metricColor(int metric);    // 曲线与卡片强调色（十六进制）
int     metricDecimals(int metric); // 显示小数位

// 遥测历史缓冲（主线程对象）
//   - 每台设备一条按时间升序的定长序列，超过 kMaxSamples 从头部丢弃（等价于环形缓冲）
//   - NetThread 的 telemetryReceived 通过队列连接进来；界面用 200 ms 定时器轮询读数
//   - 只做内存缓冲，不落库（持久化在步骤6 由 StorageWorker 负责）
class TelemetryStore : public QObject
{
    Q_OBJECT
public:
    explicit TelemetryStore(QObject *parent = nullptr);

    static int maxSamples() { return kMaxSamples; }

public slots:
    void addRecord(const TelemetryRecord &rec);
    void clear();

public:
    bool hasDevice(const QString &deviceId) const { return m_series.contains(deviceId); }
    // 该设备的全部采样（按时间升序）；无数据返回 nullptr
    const QVector<TelemetrySample> *samples(const QString &deviceId) const;
    // 最近一条采样；没有数据或 4 路均无效时返回 false
    bool latest(const QString &deviceId, TelemetrySample *out) const;
    // 返回 tMs >= sinceMs 的采样（时间窗过滤用）
    QVector<TelemetrySample> samplesSince(const QString &deviceId, qint64 sinceMs) const;

private:
    // 定长上限：1 Hz 约 20 分钟（覆盖 1/5/10 分钟时间窗，含 0.5 s 周期的余量）
    static const int kMaxSamples = 1200;

    QHash<QString, QVector<TelemetrySample>> m_series;
};

#endif // TELEMETRYSTORE_H
