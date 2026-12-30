#ifndef LOGTABLEMODEL_H
#define LOGTABLEMODEL_H

#include <QAbstractTableModel>
#include <QSortFilterProxyModel>
#include <QVector>

#include "core/types.h"

// 通信日志表模型（步骤9）：按时间顺序记录结构化日志，最新在最下面；
// 环形上限 kMaxRows（超过时一次性丢弃最早的一批，避免逐条移除）。暂停/清空由页面控制。
class LogTableModel : public QAbstractTableModel
{
    Q_OBJECT
public:
    enum Column {
        ColTime = 0,   // HH:mm:ss.zzz
        ColDir,        // 接收 / 发送 / 系统（按方向着色）
        ColLevel,      // 信息 / 成功 / 警告 / 错误（按级别着色，错误/警告整行淡底）
        ColDevice,     // 设备（系统条目可为空）
        ColType,       // HELLO / TELEMETRY / HEARTBEAT / ALARM / CMD / BAD …
        ColSummary,    // 摘要
        ColBytes,      // 报文字节数（含 '\n'）；非报文条目 “—”
        ColCount
    };

    enum Role {
        EntryRole = Qt::UserRole + 1, // LogEntry 副本（QVariant 包装）
        DirRole,                      // int(LogDirection)
        LevelRole,                    // int(LogLevel)
        DeviceRole,
        TypeRole,
        MsRole
    };

    static const int kMaxRows = 5000; // 环形缓冲上限
    static const int kDropRows = 200; // 超限时一次丢弃的最旧条数

    explicit LogTableModel(QObject *parent = nullptr);

    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    int columnCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const override;
    QVariant headerData(int section, Qt::Orientation orientation,
                        int role = Qt::DisplayRole) const override;

    void append(const LogEntry &entry);
    void appendBatch(const QVector<LogEntry> &entries); // 暂停恢复时整批补入（单次 beginInsertRows）
    void clear();
    int count() const { return m_rows.size(); }
    LogEntry entryAt(int row) const;
    const QVector<LogEntry> &entries() const { return m_rows; }

    static QString directionText(LogDirection dir);
    static QString levelText(LogLevel level);

private:
    QVector<LogEntry> m_rows;
};

// 日志筛选代理：方向 + 级别 + 设备 + 关键字（摘要/类型/设备/原始报文，大小写不敏感）
class LogFilterProxyModel : public QSortFilterProxyModel
{
    Q_OBJECT
public:
    explicit LogFilterProxyModel(QObject *parent = nullptr);

    void setDirectionFilter(int direction); // -1 = 全部；否则 LogDirection 的整数值
    void setLevelFilter(int level);         // -1 = 全部；否则 LogLevel 的整数值
    void setDeviceFilter(const QString &deviceId); // 空 = 全部
    void setKeyword(const QString &keyword);

protected:
    bool filterAcceptsRow(int sourceRow, const QModelIndex &sourceParent) const override;

private:
    int m_direction = -1;
    int m_level = -1;
    QString m_device;
    QString m_keyword;
};

#endif // LOGTABLEMODEL_H
