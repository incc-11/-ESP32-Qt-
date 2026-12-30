#include "storage.h"

#include "core/telemetrystore.h" // metricKey()：保证字段顺序与 Metric 枚举一致
#include "db/storageworker.h"

#include <QDateTime>
#include <QDebug>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QMetaObject>
#include <QThread>
#include <QTimer>

Storage::Storage(QObject *parent)
    : QObject(parent)
{
    qRegisterMetaType<TelemetryRow>("TelemetryRow");
    qRegisterMetaType<QVector<TelemetryRow>>("QVector<TelemetryRow>");
    qRegisterMetaType<AlarmRecord>("AlarmRecord");
    qRegisterMetaType<QVector<AlarmRecord>>("QVector<AlarmRecord>");
}

Storage::~Storage()
{
    shutdown();
}

TelemetryRow Storage::toRow(const TelemetryRecord &rec)
{
    TelemetryRow row;
    row.deviceId = rec.deviceId;
    row.seq = rec.seq;
    row.devTsSec = rec.devTsSec;
    row.recvMs = rec.recvMs > 0 ? rec.recvMs : QDateTime::currentMSecsSinceEpoch();
    for (int f = 0; f < FieldCount; ++f) {
        const QJsonValue v = rec.payload.value(metricKey(f));
        if (v.isDouble()) // JSON 数值统一为 double（含整数）
            row.set(f, v.toDouble());
    }
    row.payload = QString::fromUtf8(QJsonDocument(rec.payload).toJson(QJsonDocument::Compact));
    return row;
}

void Storage::start(const QString &dbPath)
{
    if (m_thread)
        return;
    m_dbPath = dbPath;

    m_thread = new QThread(this);
    m_thread->setObjectName(QStringLiteral("DBThread"));

    m_worker = new StorageWorker; // 不设 parent，才能 moveToThread
    m_worker->moveToThread(m_thread);

    connect(m_worker, &StorageWorker::opened, this, &Storage::onWorkerOpened);
    connect(m_worker, &StorageWorker::batchWritten, this,
            [this](int rows, qint64 total) {
                Q_UNUSED(rows);
                m_total = total;
                emit totalChanged(m_total);
            });
    connect(m_worker, &StorageWorker::devicesChanged, this, &Storage::devicesChanged);
    connect(m_worker, &StorageWorker::historyReady, this, &Storage::historyReady);
    connect(m_worker, &StorageWorker::alarmsLoaded, this, &Storage::alarmsLoaded);
    connect(m_worker, &StorageWorker::failed, this,
            [this](const QString &context, const QString &error) {
                const QString msg = QStringLiteral("%1 失败：%2").arg(context, error);
                m_lastError = msg;
                qWarning().noquote() << QStringLiteral("[db]") << msg;
                emit errorOccurred(msg);
            });

    // 线程启动后在 DBThread 内打开数据库（QSqlDatabase 的连接归属 DBThread）
    connect(m_thread, &QThread::started, m_worker, [this, dbPath] { m_worker->open(dbPath); });

    m_timer = new QTimer(this);
    m_timer->setInterval(kFlushIntervalMs);
    connect(m_timer, &QTimer::timeout, this, &Storage::onFlushTimeout);
    m_timer->start();

    m_opening = true;
    m_thread->start();
}

void Storage::onWorkerOpened(bool ok, const QString &dbPath, const QString &error,
                             qint64 totalRows, const QStringList &devices)
{
    m_opening = false;
    m_ready = ok;
    m_dbPath = dbPath;
    m_total = totalRows;
    if (!ok) {
        m_lastError = error;
        m_pending.clear(); // 库都打不开，缓存也没意义，避免无限堆积
        qWarning().noquote() << QStringLiteral("[db] 打开失败：") << error;
    } else {
        m_lastError.clear();
        qInfo().noquote() << QStringLiteral("[db] SQLite 就绪：%1（已有 %2 条，%3 台设备）")
                                 .arg(dbPath).arg(totalRows).arg(devices.size());
    }
    emit opened(ok, dbPath, error, totalRows, devices);
    if (ok)
        flush(); // 开库期间先缓存的遥测立刻落库
}

void Storage::appendRecord(const TelemetryRecord &rec)
{
    if (rec.deviceId.isEmpty() || m_shutdown)
        return;
    if (!m_ready && !m_opening)
        return; // 数据库打开失败：不再缓存，直接丢弃（错误已通过 opened/errorOccurred 报告）

    m_pending.append(toRow(rec));
    if (m_pending.size() > kMaxPending)
        m_pending.remove(0, m_pending.size() - kMaxPending);

    if (m_ready && m_pending.size() >= kMaxBatch)
        flush();
}

void Storage::onFlushTimeout()
{
    flush();
}

void Storage::flush()
{
    if (!m_ready || m_pending.isEmpty() || !m_worker)
        return;
    if (!m_thread || !m_thread->isRunning())
        return;

    const QVector<TelemetryRow> batch = m_pending; // Qt 隐式共享，拷贝不复制数据
    m_pending.clear();

    StorageWorker *w = m_worker;
    QMetaObject::invokeMethod(w, [w, batch] { w->insertBatch(batch); }, Qt::QueuedConnection);
}

quint64 Storage::queryHistory(const QString &deviceId, qint64 fromMs, qint64 toMs, int limit)
{
    const quint64 requestId = m_nextRequestId++;
    if (!m_ready || !m_worker || !m_thread || !m_thread->isRunning()) {
        // 数据库未就绪：异步回一个空结果，界面照常走"查询完成"的状态更新
        QMetaObject::invokeMethod(this, [this, requestId] {
            emit historyReady(requestId, QVector<TelemetryRow>(), 0, false);
        }, Qt::QueuedConnection);
        return requestId;
    }
    StorageWorker *w = m_worker;
    QMetaObject::invokeMethod(w, [w, deviceId, fromMs, toMs, limit, requestId] {
        w->queryHistory(deviceId, fromMs, toMs, limit, requestId);
    }, Qt::QueuedConnection);
    return requestId;
}

void Storage::saveAlarm(const AlarmRecord &rec)
{
    if (!m_ready || !m_worker || !m_thread || !m_thread->isRunning() || m_shutdown)
        return;
    StorageWorker *w = m_worker;
    QMetaObject::invokeMethod(w, [w, rec] { w->saveAlarm(rec); }, Qt::QueuedConnection);
}

void Storage::requestAlarms(int limit)
{
    if (!m_ready || !m_worker || !m_thread || !m_thread->isRunning() || m_shutdown) {
        // 数据库不可用：异步回空结果，告警中心仍可查看本会话内存中的告警
        QMetaObject::invokeMethod(this, [this] {
            emit alarmsLoaded(QVector<AlarmRecord>());
        }, Qt::QueuedConnection);
        return;
    }
    StorageWorker *w = m_worker;
    QMetaObject::invokeMethod(w, [w, limit] { w->loadAlarms(limit); }, Qt::QueuedConnection);
}

void Storage::shutdown()
{
    if (m_shutdown)
        return;
    m_shutdown = true;

    if (m_timer) {
        m_timer->stop();
        delete m_timer;
        m_timer = nullptr;
    }

    if (m_thread && m_thread->isRunning() && m_worker) {
        // 先把缓冲里剩下的遥测阻塞写完（等 DBThread 真正提交），再关库，避免最后 0.5 s 数据丢失
        if (m_ready && !m_pending.isEmpty()) {
            const QVector<TelemetryRow> batch = m_pending;
            m_pending.clear();
            StorageWorker *w = m_worker;
            QMetaObject::invokeMethod(w, [w, batch] { w->insertBatch(batch); },
                                      Qt::BlockingQueuedConnection);
        }
        StorageWorker *w = m_worker;
        QMetaObject::invokeMethod(w, [w] { w->shutdown(); }, Qt::BlockingQueuedConnection);
        m_thread->quit();
        m_thread->wait(5000);
    }
    delete m_worker; // 线程已退出，安全释放
    m_worker = nullptr;
    m_ready = false;
}
