#ifndef STORAGE_H
#define STORAGE_H

#include <QObject>
#include <QString>
#include <QStringList>
#include <QVector>

#include "core/types.h"

class QThread;
class QTimer;
class StorageWorker;

// 主线程侧的存储门面：
//   - 拥有 DBThread（QThread）+ StorageWorker，所有 SQL 都在 DBThread 里执行
//   - 遥测先进入内存缓冲，由 500 ms 定时器合并成一批（最多 200 条/批）交给 DBThread
//     开事务写入：10 Hz×N 台设备也不会每条遥测都 fsync 一次，界面线程不做任何磁盘 IO
//   - 对界面只暴露 opened / totalChanged / devicesChanged / historyReady / errorOccurred 信号
//   - 退出时 shutdown()：先阻塞等待剩余缓冲写完，再在 DBThread 里关库、移除连接
class Storage : public QObject
{
    Q_OBJECT
public:
    explicit Storage(QObject *parent = nullptr);
    ~Storage() override;

    // 启动 DBThread 并打开（或创建）数据库；之后 appendRecord 才有效
    void start(const QString &dbPath);

    // 收到一条遥测：转成扁平行进入内存缓冲，攒够 kMaxBatch 或 500 ms 到点就落库
    void appendRecord(const TelemetryRecord &rec);
    // 立即把缓冲交给 DBThread（定时器/退出前调用）
    void flush();

    // 异步查询历史：结果通过 historyReady 返回；返回值是本次请求号，界面据此丢弃过期结果
    quint64 queryHistory(const QString &deviceId, qint64 fromMs, qint64 toMs,
                         int limit = kDefaultLimit);

    // 告警历史（步骤8）：按 alarm_id 覆盖保存；数据库未就绪时静默忽略（告警仍保留在内存）
    void saveAlarm(const AlarmRecord &rec);
    // 启动时载入最近 limit 条告警历史，结果通过 alarmsLoaded 返回
    void requestAlarms(int limit = 2000);

    // 冲刷缓冲 -> 关库 -> 退出并回收 DBThread（幂等，析构时也会调用）
    void shutdown();

    bool isReady() const { return m_ready; }
    bool isOpening() const { return m_opening; }
    QString dbPath() const { return m_dbPath; }
    qint64 totalRows() const { return m_total; }
    int pendingCount() const { return m_pending.size(); }
    QString lastError() const { return m_lastError; }

    static const int kDefaultLimit = 5000;   // 历史页单次最多取多少条
    static const int kFlushIntervalMs = 500; // 合批窗口
    static const int kMaxBatch = 200;        // 单批上限（触发提前落库）
    static const int kMaxPending = 4000;     // 开库期间最多先缓存多少条，超出丢最旧

signals:
    void opened(bool ok, const QString &dbPath, const QString &error,
                qint64 totalRows, const QStringList &devices);
    void totalChanged(qint64 totalRows);
    void devicesChanged(const QStringList &devices);
    void historyReady(quint64 requestId, const QVector<TelemetryRow> &rows,
                      qint64 matched, bool truncated);
    void alarmsLoaded(const QVector<AlarmRecord> &rows);
    // 已格式化的错误文本，界面直接写日志即可
    void errorOccurred(const QString &message);

private slots:
    void onFlushTimeout();

private:
    void onWorkerOpened(bool ok, const QString &dbPath, const QString &error,
                        qint64 totalRows, const QStringList &devices);

    static TelemetryRow toRow(const TelemetryRecord &rec);

    QThread *m_thread = nullptr;
    StorageWorker *m_worker = nullptr;
    QTimer *m_timer = nullptr;

    QVector<TelemetryRow> m_pending;
    QString m_dbPath;
    QString m_lastError;
    qint64 m_total = 0;
    quint64 m_nextRequestId = 1;
    bool m_ready = false;
    bool m_opening = false;
    bool m_shutdown = false;
};

#endif // STORAGE_H
