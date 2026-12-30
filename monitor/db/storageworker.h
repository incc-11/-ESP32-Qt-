#ifndef STORAGEWORKER_H
#define STORAGEWORKER_H

#include <QObject>
#include <QSqlDatabase>
#include <QStringList>
#include <QVector>

#include "core/types.h"

// 存储线程对象（跑在 DBThread 里）
//   - 独占一个 QSqlDatabase 连接（连接名 "monitor_storage"），Qt 规定连接只能在创建它的线程里使用，
//     所以这里所有 SQL 都在 DBThread 执行，主线程只通过队列调用它的槽，不直接碰数据库
//   - 写入走事务批量 INSERT；查询用只读 SELECT + 参数绑定（不拼字符串）
//   - 不继承/不依赖任何界面对象，可单独用 QTest 或脚本驱动
class StorageWorker : public QObject
{
    Q_OBJECT
public:
    explicit StorageWorker(QObject *parent = nullptr);
    ~StorageWorker() override;

    // 连接名：同一进程只有一个 Storage（Monitor），固定名字方便排查
    static QString connectionName() { return QStringLiteral("monitor_storage"); }

public slots:
    // 打开（不存在则创建）数据库文件、建表建索引，成功后发 opened
    void open(const QString &dbPath);
    // 一个批次在一个事务里插入；成功发 batchWritten
    void insertBatch(const QVector<TelemetryRow> &rows);
    // 按设备（空=全部）+ 接收时间闭区间 [fromMs, toMs] 查历史，最新在前，最多 limit 条
    void queryHistory(const QString &deviceId, qint64 fromMs, qint64 toMs,
                      int limit, quint64 requestId);
    // 告警：按 alarm_id 覆盖写入（INSERT OR REPLACE），最新状态即最终状态
    void saveAlarm(const AlarmRecord &rec);
    // 启动时载入最近 limit 条告警历史（最新在前），通过 alarmsLoaded 返回
    void loadAlarms(int limit);
    // 关库并移除连接（退出前由主线程 BlockingQueuedConnection 调用）
    void shutdown();

signals:
    void opened(bool ok, const QString &dbPath, const QString &error,
                qint64 totalRows, const QStringList &devices);
    void batchWritten(int rows, qint64 totalRows);
    void devicesChanged(const QStringList &devices);
    void historyReady(quint64 requestId, const QVector<TelemetryRow> &rows,
                      qint64 matched, bool truncated);
    void alarmsLoaded(const QVector<AlarmRecord> &rows);
    void failed(const QString &context, const QString &error);

private:
    bool ensureSchema();
    bool execSimple(const QString &sql, const QString &context);
    qint64 countRows();
    QStringList selectDevices();
    bool recordNewDevices(const QVector<TelemetryRow> &rows);

    QSqlDatabase m_db;
    QStringList  m_devices;   // 库里出现过的设备（升序），用于通知界面刷新筛选下拉
    qint64       m_total = 0; // 当前库里 telemetry 总行数（open 时查一次，之后按写入累加）
    bool         m_open = false;
};

#endif // STORAGEWORKER_H
