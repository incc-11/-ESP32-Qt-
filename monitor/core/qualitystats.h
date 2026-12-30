#ifndef QUALITYSTATS_H
#define QUALITYSTATS_H

#include <QHash>
#include <QObject>
#include <QQueue>
#include <QString>
#include <QVector>

// 通信质量统计（步骤9，主线程）
//   输入：MainWindow 在收帧/发帧/非法帧/上下线/命令 ack 时调用对应方法
//   口径：
//     - 接收帧 = 解析成功的一帧（hello / telemetry / heartbeat / event / ack）
//     - 发送帧 = 监控端实际写入 socket 的 cmd 帧
//     - 非法/异常帧 = 传输层坏帧（超长/缓冲溢出）或协议层校验失败（badFrame 信号）
//     - 序号丢失 = 同会话内 telemetry.seq 跳变时中间缺的条数；(lastSeq+1 .. seq-1)
//     - 丢包率 = 丢失 / (收到 telemetry + 丢失)；完整率 = 1 - 丢包率
//     - 重连 = 会话数 - 1（每次 hello 开一个新会话，同设备第 2 次起算重连）
//     - 掉线 = 离线事件次数（连接断开 / 心跳超时 / 被新连接替换）；超时掉线单列
//     - 命令时延 = 命令发出到收到 ack（成功或失败）的毫秒差，只统计收到 ack 的命令
//   速率用 5 s 滑动窗口计算，不依赖定时清零。
struct DeviceQuality {
    QString deviceId;
    bool    online = false;
    int     sessions = 0;        // hello 次数（会话数）
    int     rxFrames = 0;        // 解析成功的接收帧
    int     txFrames = 0;        // 下发 cmd 帧
    qint64  rxBytes = 0;
    qint64  txBytes = 0;
    int     telemetry = 0;
    int     heartbeat = 0;
    int     events = 0;
    int     ackFrames = 0;
    int     otherRx = 0;         // 兜底：未知/其它合法帧
    int     badFrames = 0;       // 归属到该设备的非法/异常帧
    int     seqLost = 0;
    int     seqDup = 0;
    int     seqOutOfOrder = 0;
    int     offlineCount = 0;
    int     timeoutOffline = 0;
    int     rttCount = 0;
    double  rttSumMs = 0.0;
    int     rttLastMs = 0;
    int     rttMaxMs = 0;
    qint64  firstSeenMs = 0;
    qint64  lastActiveMs = 0;    // 最近一次有效帧时刻
    qint64  lastSeq = -1;        // 当前会话最近一条 telemetry.seq
    qint64  onlineSinceMs = 0;   // 本次上线时刻（离线为 0）

    int telemetryTotal() const { return telemetry + seqLost; }
    double lossRate() const
    {
        const int total = telemetryTotal();
        return total > 0 ? static_cast<double>(seqLost) / total : 0.0;
    }
    double completeness() const { return 1.0 - lossRate(); }
    double avgRttMs() const { return rttCount > 0 ? rttSumMs / rttCount : -1.0; }
    int reconnects() const { return sessions > 1 ? sessions - 1 : 0; }
};

struct QualityTotals {
    int    rxFrames = 0;
    int    txFrames = 0;
    qint64 rxBytes = 0;
    qint64 txBytes = 0;
    int    badFrames = 0;
    int    telemetry = 0;
    int    heartbeat = 0;
    int    events = 0;
    int    ackFrames = 0;
    int    seqLost = 0;
    int    seqDup = 0;
    int    seqOutOfOrder = 0;
    int    sessions = 0;
    int    offlineCount = 0;
    int    timeoutOffline = 0;
    int    rttCount = 0;
    double rttSumMs = 0.0;
    int    rttLastMs = 0;
    int    rttMaxMs = 0;
    qint64 startMs = 0;

    int telemetryTotal() const { return telemetry + seqLost; }
    double lossRate() const
    {
        const int total = telemetryTotal();
        return total > 0 ? static_cast<double>(seqLost) / total : 0.0;
    }
    double completeness() const { return 1.0 - lossRate(); }
    double avgRttMs() const { return rttCount > 0 ? rttSumMs / rttCount : -1.0; }
};

class QualityStats : public QObject
{
    Q_OBJECT
public:
    static const int kRateWindowMs = 5000; // 速率滑动窗口

    explicit QualityStats(QObject *parent = nullptr);

    // 清零全部计数并重置滑动窗口与起点（日志不受影响；仍在线设备的在线状态保留）
    void reset(qint64 nowMs = 0);

    // ---- 接收侧（解析成功的帧） ----
    void recordHello(const QString &deviceId, int bytes);
    void recordTelemetry(const QString &deviceId, qint64 seq, int bytes);
    void recordHeartbeat(const QString &deviceId, int bytes);
    void recordEvent(const QString &deviceId, int bytes);
    void recordAck(const QString &deviceId, int bytes);
    void recordOtherRx(const QString &deviceId, int bytes);

    // ---- 发送侧 / 异常 / 上下线 / 时延 ----
    void recordCommandTx(const QString &deviceId, int bytes);
    // deviceId 可为空（hello 之前的坏帧无法归属到设备）
    void recordBadFrame(const QString &deviceId, int bytes = 0);
    void setOnline(const QString &deviceId, bool online, const QString &reason = QString());
    void recordRtt(const QString &deviceId, int ms);

    const QualityTotals &totals() const { return m_totals; }
    // 按 deviceId 升序
    QVector<DeviceQuality> devices() const;
    DeviceQuality device(const QString &deviceId) const;

    // 5 s 滑动窗口速率（nowMs = 当前毫秒；窗口未满 5 s 时按实际运行时长折算，最少按 1 s）
    double rxFramesPerSec(qint64 nowMs) const;
    double txFramesPerSec(qint64 nowMs) const;
    double rxBytesPerSec(qint64 nowMs) const;
    double txBytesPerSec(qint64 nowMs) const;

    // 展示辅助：字节数（B / KB / MB）与 0~1 比例（保留 1 位小数）
    static QString formatBytes(qint64 bytes);
    static QString formatPercent(double ratio);

private:
    struct Sample {
        qint64 ms = 0;
        int bytes = 0;
    };
    DeviceQuality &ensure(const QString &deviceId);
    DeviceQuality &noteRx(const QString &deviceId, int bytes, qint64 nowMs);
    void addWindow(QQueue<Sample> &q, int bytes, qint64 nowMs) const;
    double ratePerSec(const QQueue<Sample> &q, bool bytes, qint64 nowMs) const;
    static double windowSec(const QualityTotals &t, qint64 nowMs);

    QualityTotals m_totals;
    QHash<QString, DeviceQuality> m_devices;
    QQueue<Sample> m_rxWindow; // 每条 = 一帧
    QQueue<Sample> m_txWindow;
    mutable qint64 m_lastPruneMs = 0;
};

#endif // QUALITYSTATS_H
