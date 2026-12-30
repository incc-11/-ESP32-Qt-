#include "storageworker.h"

#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QSqlError>
#include <QSqlQuery>
#include <QVariant>

#include <algorithm>

namespace {

// 4 个指标列统一按 TelemetryField 顺序绑定：无效指标绑 NULL（不是 0）
void bindRow(QSqlQuery &q, const TelemetryRow &r)
{
    q.bindValue(0, r.deviceId);
    q.bindValue(1, r.seq);
    q.bindValue(2, r.devTsSec);
    q.bindValue(3, r.recvMs);
    for (int f = 0; f < FieldCount; ++f) {
        if (r.has(f))
            q.bindValue(4 + f, r.value[f]);
        else
            q.bindValue(4 + f, QVariant(QVariant::Double)); // SQL NULL
    }
    q.bindValue(8, r.payload);
}

} // namespace

StorageWorker::StorageWorker(QObject *parent)
    : QObject(parent)
{
    qRegisterMetaType<TelemetryRow>("TelemetryRow");
    qRegisterMetaType<QVector<TelemetryRow>>("QVector<TelemetryRow>");
    qRegisterMetaType<AlarmRecord>("AlarmRecord");
    qRegisterMetaType<QVector<AlarmRecord>>("QVector<AlarmRecord>");
}

StorageWorker::~StorageWorker()
{
    // 正常情况下 shutdown() 已在 DBThread 里执行过；这里只是兜底
    if (m_db.isValid()) {
        if (m_db.isOpen())
            m_db.close();
        m_db = QSqlDatabase();
        if (QSqlDatabase::contains(connectionName()))
            QSqlDatabase::removeDatabase(connectionName());
    }
}

bool StorageWorker::execSimple(const QString &sql, const QString &context)
{
    QSqlQuery q(m_db);
    if (!q.exec(sql)) {
        emit failed(context, q.lastError().text());
        return false;
    }
    return true;
}

bool StorageWorker::ensureSchema()
{
    // WAL：读写不互相阻塞，监控端持续写时 python/外部工具也能读；synchronous=NORMAL 兼顾速度与安全
    if (!execSimple(QStringLiteral("PRAGMA journal_mode=WAL"), QStringLiteral("设置 WAL")))
        return false;
    if (!execSimple(QStringLiteral("PRAGMA synchronous=NORMAL"), QStringLiteral("设置 synchronous")))
        return false;
    if (!execSimple(QStringLiteral("PRAGMA busy_timeout=3000"), QStringLiteral("设置 busy_timeout")))
        return false;

    // temp/humi/light/co2 允许 NULL：设备少报某路指标时不能和"真实的 0"混为一谈
    const QString createTable = QStringLiteral(
        "CREATE TABLE IF NOT EXISTS telemetry ("
        "  id        INTEGER PRIMARY KEY AUTOINCREMENT,"
        "  device_id TEXT    NOT NULL,"
        "  seq       INTEGER NOT NULL,"
        "  dev_ts    INTEGER NOT NULL DEFAULT 0,"
        "  recv_ms   INTEGER NOT NULL,"
        "  temp      REAL,"
        "  humi      REAL,"
        "  light     REAL,"
        "  co2       REAL,"
        "  payload   TEXT    NOT NULL DEFAULT ''"
        ")");
    if (!execSimple(createTable, QStringLiteral("建表 telemetry")))
        return false;

    // 按设备查历史 + 滑动时间窗走 (device_id, recv_ms)；"全部设备"按时间走 idx_telemetry_recv
    if (!execSimple(QStringLiteral("CREATE INDEX IF NOT EXISTS idx_telemetry_dev_recv "
                                   "ON telemetry(device_id, recv_ms)"),
                    QStringLiteral("建索引 idx_telemetry_dev_recv")))
        return false;
    if (!execSimple(QStringLiteral("CREATE INDEX IF NOT EXISTS idx_telemetry_recv "
                                   "ON telemetry(recv_ms)"),
                    QStringLiteral("建索引 idx_telemetry_recv")))
        return false;

    // 告警历史（步骤8）：alarm_id 主键，状态变更直接覆盖整行；value/threshold 可为 NULL（事件类告警没有数值）
    const QString createAlarms = QStringLiteral(
        "CREATE TABLE IF NOT EXISTS alarms ("
        "  alarm_id      TEXT PRIMARY KEY,"
        "  device_id     TEXT NOT NULL,"
        "  metric        TEXT NOT NULL,"
        "  title         TEXT NOT NULL,"
        "  source        TEXT NOT NULL,"
        "  severity      INTEGER NOT NULL,"
        "  state         INTEGER NOT NULL,"
        "  value         REAL,"
        "  peak          REAL,"
        "  threshold     REAL,"
        "  has_value     INTEGER NOT NULL DEFAULT 0,"
        "  has_threshold INTEGER NOT NULL DEFAULT 0,"
        "  started_ms    INTEGER NOT NULL,"
        "  updated_ms    INTEGER NOT NULL DEFAULT 0,"
        "  acked_ms      INTEGER NOT NULL DEFAULT 0,"
        "  ended_ms      INTEGER NOT NULL DEFAULT 0,"
        "  samples       INTEGER NOT NULL DEFAULT 0,"
        "  message       TEXT NOT NULL DEFAULT ''"
        ")");
    if (!execSimple(createAlarms, QStringLiteral("建表 alarms")))
        return false;
    if (!execSimple(QStringLiteral("CREATE INDEX IF NOT EXISTS idx_alarms_started "
                                   "ON alarms(started_ms DESC)"),
                    QStringLiteral("建索引 idx_alarms_started")))
        return false;
    if (!execSimple(QStringLiteral("CREATE INDEX IF NOT EXISTS idx_alarms_device "
                                   "ON alarms(device_id, started_ms DESC)"),
                    QStringLiteral("建索引 idx_alarms_device")))
        return false;
    // user_version: 1 = telemetry 表；2 = 增加 alarms 表（老库打开时自动建表并升级版本号）
    if (!execSimple(QStringLiteral("PRAGMA user_version=2"), QStringLiteral("写 user_version")))
        return false;
    return true;
}

qint64 StorageWorker::countRows()
{
    QSqlQuery q(m_db);
    if (!q.exec(QStringLiteral("SELECT COUNT(*) FROM telemetry")) || !q.next())
        return 0;
    return q.value(0).toLongLong();
}

QStringList StorageWorker::selectDevices()
{
    QStringList out;
    QSqlQuery q(m_db);
    q.setForwardOnly(true);
    if (!q.exec(QStringLiteral("SELECT DISTINCT device_id FROM telemetry ORDER BY device_id")))
        return out;
    while (q.next())
        out << q.value(0).toString();
    return out;
}

bool StorageWorker::recordNewDevices(const QVector<TelemetryRow> &rows)
{
    bool added = false;
    for (const TelemetryRow &r : rows) {
        // m_devices 保持升序，直接 lower_bound 判断是否已存在
        auto it = std::lower_bound(m_devices.begin(), m_devices.end(), r.deviceId);
        if (it == m_devices.end() || *it != r.deviceId) {
            m_devices.insert(it, r.deviceId);
            added = true;
        }
    }
    if (added)
        emit devicesChanged(m_devices);
    return added;
}

void StorageWorker::open(const QString &dbPath)
{
    const QString conn = connectionName();

    // 若之前开过，先干净地关掉（QSqlDatabase 的所有副本都要销毁后才能 removeDatabase）
    if (m_db.isValid()) {
        if (m_db.isOpen())
            m_db.close();
        m_db = QSqlDatabase();
        if (QSqlDatabase::contains(conn))
            QSqlDatabase::removeDatabase(conn);
    }
    m_open = false;
    m_total = 0;
    m_devices.clear();

    const QString absPath = QFileInfo(dbPath).absoluteFilePath();
    const QDir dir = QFileInfo(absPath).absoluteDir();
    if (!dir.exists() && !dir.mkpath(QStringLiteral("."))) {
        emit opened(false, absPath,
                    QStringLiteral("无法创建数据库目录：%1").arg(dir.absolutePath()),
                    0, QStringList());
        return;
    }

    if (!QSqlDatabase::isDriverAvailable(QStringLiteral("QSQLITE"))) {
        emit opened(false, absPath,
                    QStringLiteral("Qt SQLite 驱动不可用（检查 sqldrivers/qsqlite.dll）"),
                    0, QStringList());
        return;
    }

    m_db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), conn);
    m_db.setDatabaseName(absPath);
    if (!m_db.open()) {
        const QString err = m_db.lastError().text();
        m_db = QSqlDatabase();
        if (QSqlDatabase::contains(conn))
            QSqlDatabase::removeDatabase(conn);
        emit opened(false, absPath, err, 0, QStringList());
        return;
    }

    if (!ensureSchema()) {
        const QString err = m_db.lastError().text();
        m_db.close();
        m_db = QSqlDatabase();
        if (QSqlDatabase::contains(conn))
            QSqlDatabase::removeDatabase(conn);
        emit opened(false, absPath, err.isEmpty() ? QStringLiteral("建表失败") : err,
                    0, QStringList());
        return;
    }

    m_open = true;
    m_total = countRows();
    m_devices = selectDevices();
    emit opened(true, absPath, QString(), m_total, m_devices);
}

void StorageWorker::insertBatch(const QVector<TelemetryRow> &rows)
{
    if (rows.isEmpty())
        return;
    if (!m_open) {
        emit failed(QStringLiteral("入库"), QStringLiteral("数据库未打开，丢弃 %1 条").arg(rows.size()));
        return;
    }

    if (!m_db.transaction()) {
        emit failed(QStringLiteral("入库"), QStringLiteral("开启事务失败：%1").arg(m_db.lastError().text()));
        return;
    }

    QSqlQuery q(m_db);
    if (!q.prepare(QStringLiteral(
            "INSERT INTO telemetry(device_id, seq, dev_ts, recv_ms, temp, humi, light, co2, payload) "
            "VALUES(?, ?, ?, ?, ?, ?, ?, ?, ?)"))) {
        m_db.rollback();
        emit failed(QStringLiteral("入库"), QStringLiteral("准备 INSERT 失败：%1").arg(q.lastError().text()));
        return;
    }

    int written = 0;
    for (const TelemetryRow &r : rows) {
        bindRow(q, r);
        if (!q.exec()) {
            const QString err = q.lastError().text();
            m_db.rollback(); // 整批回滚，避免只写半批造成序号缺口
            emit failed(QStringLiteral("入库"),
                        QStringLiteral("写入失败（已回滚 %1 条）：%2").arg(written).arg(err));
            return;
        }
        ++written;
    }

    if (!m_db.commit()) {
        const QString err = m_db.lastError().text();
        m_db.rollback();
        emit failed(QStringLiteral("入库"), QStringLiteral("提交失败：%1").arg(err));
        return;
    }

    m_total += written;
    emit batchWritten(written, m_total);
    recordNewDevices(rows);
}

void StorageWorker::queryHistory(const QString &deviceId, qint64 fromMs, qint64 toMs,
                                 int limit, quint64 requestId)
{
    if (!m_open) {
        emit historyReady(requestId, QVector<TelemetryRow>(), 0, false);
        return;
    }
    if (limit <= 0)
        limit = 5000;

    QString where = QStringLiteral("1=1");
    QVariantList binds;
    if (!deviceId.isEmpty()) {
        where += QStringLiteral(" AND device_id = ?");
        binds << deviceId;
    }
    if (fromMs > 0) {
        where += QStringLiteral(" AND recv_ms >= ?");
        binds << fromMs;
    }
    if (toMs > 0) {
        where += QStringLiteral(" AND recv_ms <= ?");
        binds << toMs;
    }

    // 先查匹配总数，界面据此显示 "共 N 条 / 显示最新 M 条"
    qint64 matched = 0;
    {
        QSqlQuery cq(m_db);
        if (!cq.prepare(QStringLiteral("SELECT COUNT(*) FROM telemetry WHERE ") + where)) {
            emit failed(QStringLiteral("查询历史"), cq.lastError().text());
            emit historyReady(requestId, QVector<TelemetryRow>(), 0, false);
            return;
        }
        for (const QVariant &b : binds)
            cq.addBindValue(b);
        if (cq.exec() && cq.next())
            matched = cq.value(0).toLongLong();
    }

    // 最新在前：recv_ms 降序，同一毫秒内按自增 id 降序（保证顺序稳定）
    QSqlQuery q(m_db);
    q.setForwardOnly(true);
    if (!q.prepare(QStringLiteral(
            "SELECT id, device_id, seq, dev_ts, recv_ms, temp, humi, light, co2, payload "
            "FROM telemetry WHERE ") + where +
            QStringLiteral(" ORDER BY recv_ms DESC, id DESC LIMIT ?"))) {
        emit failed(QStringLiteral("查询历史"), q.lastError().text());
        emit historyReady(requestId, QVector<TelemetryRow>(), matched, false);
        return;
    }
    for (const QVariant &b : binds)
        q.addBindValue(b);
    q.addBindValue(limit);

    QVector<TelemetryRow> rows;
    if (!q.exec()) {
        emit failed(QStringLiteral("查询历史"), q.lastError().text());
        emit historyReady(requestId, QVector<TelemetryRow>(), matched, false);
        return;
    }
    while (q.next()) {
        TelemetryRow r;
        r.id = q.value(0).toLongLong();
        r.deviceId = q.value(1).toString();
        r.seq = q.value(2).toLongLong();
        r.devTsSec = q.value(3).toLongLong();
        r.recvMs = q.value(4).toLongLong();
        for (int f = 0; f < FieldCount; ++f) {
            const QVariant v = q.value(5 + f);
            if (!v.isNull())
                r.set(f, v.toDouble());
        }
        r.payload = q.value(9).toString();
        rows.append(r);
    }

    const bool truncated = (matched > rows.size());
    emit historyReady(requestId, rows, matched, truncated);
}

void StorageWorker::saveAlarm(const AlarmRecord &rec)
{
    if (!m_open || rec.alarmId.isEmpty())
        return;

    QSqlQuery q(m_db);
    if (!q.prepare(QStringLiteral(
            "INSERT OR REPLACE INTO alarms(alarm_id, device_id, metric, title, source, severity, "
            "state, value, peak, threshold, has_value, has_threshold, started_ms, updated_ms, "
            "acked_ms, ended_ms, samples, message) VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?)"))) {
        emit failed(QStringLiteral("保存告警"), QStringLiteral("准备 INSERT 失败：%1")
                                                   .arg(q.lastError().text()));
        return;
    }
    q.bindValue(0, rec.alarmId);
    q.bindValue(1, rec.deviceId);
    q.bindValue(2, rec.metric);
    q.bindValue(3, rec.title);
    q.bindValue(4, rec.source);
    q.bindValue(5, static_cast<int>(rec.severity));
    q.bindValue(6, static_cast<int>(rec.state));
    q.bindValue(7, rec.hasValue ? QVariant(rec.value) : QVariant(QVariant::Double));
    q.bindValue(8, rec.peak);
    q.bindValue(9, rec.hasThreshold ? QVariant(rec.threshold) : QVariant(QVariant::Double));
    q.bindValue(10, rec.hasValue ? 1 : 0);
    q.bindValue(11, rec.hasThreshold ? 1 : 0);
    q.bindValue(12, rec.startedMs);
    q.bindValue(13, rec.updatedMs);
    q.bindValue(14, rec.ackedMs);
    q.bindValue(15, rec.endedMs);
    q.bindValue(16, rec.samples);
    q.bindValue(17, rec.message);
    if (!q.exec()) {
        emit failed(QStringLiteral("保存告警"), QStringLiteral("%1 写入失败：%2")
                                                   .arg(rec.alarmId, q.lastError().text()));
    }
}

void StorageWorker::loadAlarms(int limit)
{
    QVector<AlarmRecord> rows;
    if (!m_open) {
        emit alarmsLoaded(rows);
        return;
    }
    if (limit <= 0)
        limit = 2000;

    QSqlQuery q(m_db);
    q.setForwardOnly(true);
    if (!q.prepare(QStringLiteral(
            "SELECT alarm_id, device_id, metric, title, source, severity, state, value, peak, "
            "threshold, has_value, has_threshold, started_ms, updated_ms, acked_ms, ended_ms, "
            "samples, message FROM alarms ORDER BY started_ms DESC, alarm_id DESC LIMIT ?"))) {
        emit failed(QStringLiteral("载入告警"), q.lastError().text());
        emit alarmsLoaded(rows);
        return;
    }
    q.addBindValue(limit);
    if (!q.exec()) {
        emit failed(QStringLiteral("载入告警"), q.lastError().text());
        emit alarmsLoaded(rows);
        return;
    }
    while (q.next()) {
        AlarmRecord r;
        r.alarmId = q.value(0).toString();
        r.deviceId = q.value(1).toString();
        r.metric = q.value(2).toString();
        r.title = q.value(3).toString();
        r.source = q.value(4).toString();
        r.severity = (q.value(5).toInt() == static_cast<int>(AlarmSeverity::Critical))
                         ? AlarmSeverity::Critical
                         : AlarmSeverity::Warning;
        const int st = q.value(6).toInt();
        r.state = (st == static_cast<int>(AlarmState::Acknowledged)) ? AlarmState::Acknowledged
                  : (st == static_cast<int>(AlarmState::Cleared))    ? AlarmState::Cleared
                                                                     : AlarmState::Active;
        r.hasValue = (q.value(10).toInt() != 0);
        r.hasThreshold = (q.value(11).toInt() != 0);
        r.value = q.value(7).toDouble();
        r.peak = q.value(8).toDouble();
        r.threshold = q.value(9).toDouble();
        r.startedMs = q.value(12).toLongLong();
        r.updatedMs = q.value(13).toLongLong();
        r.ackedMs = q.value(14).toLongLong();
        r.endedMs = q.value(15).toLongLong();
        r.samples = q.value(16).toInt();
        r.message = q.value(17).toString();
        rows.append(r);
    }
    emit alarmsLoaded(rows);
}

void StorageWorker::shutdown()
{
    if (m_db.isValid()) {
        if (m_db.isOpen())
            m_db.close();
        m_db = QSqlDatabase();
    }
    if (QSqlDatabase::contains(connectionName()))
        QSqlDatabase::removeDatabase(connectionName());
    m_open = false;
}
