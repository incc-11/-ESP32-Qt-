#include "telemetrystore.h"

#include <QDateTime>
#include <QJsonValue>

#include <algorithm>

namespace {

struct MetricInfo {
    const char *key;
    const char *name;
    const char *unit;
    const char *color;
    int decimals;
};

// 顺序必须与 Metric 枚举一致
const MetricInfo kMetricInfo[MetricCount] = {
    { "temp",  "温度", "℃",  "#f97316", 1 },
    { "humi",  "湿度", "%",  "#3b82f6", 1 },
    { "light", "光照", "lx", "#ca8a04", 0 },
    { "co2",   "CO₂",  "ppm", "#10b981", 0 }
};

} // namespace

QString metricKey(int metric)
{
    return QString::fromUtf8(kMetricInfo[metric].key);
}

QString metricName(int metric)
{
    return QString::fromUtf8(kMetricInfo[metric].name);
}

QString metricUnit(int metric)
{
    return QString::fromUtf8(kMetricInfo[metric].unit);
}

QString metricColor(int metric)
{
    return QString::fromUtf8(kMetricInfo[metric].color);
}

int metricDecimals(int metric)
{
    return kMetricInfo[metric].decimals;
}

TelemetryStore::TelemetryStore(QObject *parent)
    : QObject(parent)
{
}

void TelemetryStore::addRecord(const TelemetryRecord &rec)
{
    if (rec.deviceId.isEmpty())
        return;

    TelemetrySample sample;
    sample.tMs = rec.recvMs > 0 ? rec.recvMs : QDateTime::currentMSecsSinceEpoch();

    bool any = false;
    for (int m = 0; m < MetricCount; ++m) {
        const QJsonValue v = rec.payload.value(metricKey(m));
        if (v.isDouble()) { // JSON 数值在 Qt 中统一是 double（含整数值）
            sample.value[m] = v.toDouble();
            sample.valid[m] = true;
            any = true;
        }
    }
    if (!any)
        return; // payload 里没有任何已知指标（纯未知字段），不占缓冲

    QVector<TelemetrySample> &vec = m_series[rec.deviceId];
    vec.append(sample);
    if (vec.size() > kMaxSamples)
        vec.remove(0, vec.size() - kMaxSamples);
}

void TelemetryStore::clear()
{
    m_series.clear();
}

const QVector<TelemetrySample> *TelemetryStore::samples(const QString &deviceId) const
{
    auto it = m_series.constFind(deviceId);
    return it == m_series.constEnd() ? nullptr : &it.value();
}

bool TelemetryStore::latest(const QString &deviceId, TelemetrySample *out) const
{
    auto it = m_series.constFind(deviceId);
    if (it == m_series.constEnd() || it.value().isEmpty())
        return false;
    if (out)
        *out = it.value().last();
    return true;
}

QVector<TelemetrySample> TelemetryStore::samplesSince(const QString &deviceId, qint64 sinceMs) const
{
    QVector<TelemetrySample> out;
    auto it = m_series.constFind(deviceId);
    if (it == m_series.constEnd())
        return out;

    const QVector<TelemetrySample> &vec = it.value();
    auto pos = std::lower_bound(vec.cbegin(), vec.cend(), sinceMs,
                                [](const TelemetrySample &s, qint64 t) { return s.tMs < t; });
    out.reserve(static_cast<int>(vec.cend() - pos));
    for (; pos != vec.cend(); ++pos)
        out.append(*pos);
    return out;
}
