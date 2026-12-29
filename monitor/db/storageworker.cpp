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
    if (!execSimple(QStringLiteral("PRAGMA user_version=1"), QStringLiteral("写 user_version")))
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
