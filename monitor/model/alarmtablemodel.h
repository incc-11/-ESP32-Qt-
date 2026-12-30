#ifndef ALARMTABLEMODEL_H
#define ALARMTABLEMODEL_H

#include <QAbstractTableModel>
#include <QSortFilterProxyModel>
#include <QString>
#include <QVector>

#include "core/types.h"

// 告警表模型（步骤8）：最新触发的在最上面；活动告警随遥测原位刷新当前值/峰值/持续时长
class AlarmTableModel : public QAbstractTableModel
{
    Q_OBJECT
public:
    enum Column {
        ColState = 0,   // 活动 / 已确认 / 已恢复（着色）
        ColStarted,     // 首次触发 HH:mm:ss
        ColDevice,      // 设备
        ColAlarm,       // 温度超限 / 传感器故障 ...
        ColSeverity,    // 严重 / 警告
        ColValue,       // 当前值
        ColPeak,        // 活动期间峰值
        ColThreshold,   // 触发阈值
        ColDuration,    // 持续时长（活动=到现在；已恢复=结束-开始）
        ColAcked,       // 确认时间
        ColEnded,       // 恢复时间
        ColSource,      // 规则判定 / 设备上报
        ColCount
    };

    enum Role {
        DeviceRole = Qt::UserRole + 1,
        StateRole,      // int(AlarmState)
        SeverityRole,   // int(AlarmSeverity)
        AlarmIdRole,
        StartMsRole
    };

    explicit AlarmTableModel(QObject *parent = nullptr);

    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    int columnCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const override;
    QVariant headerData(int section, Qt::Orientation orientation,
                        int role = Qt::DisplayRole) const override;

    void setRecords(const QVector<AlarmRecord> &rows);
    void addRecord(const AlarmRecord &rec);    // 已存在则原位更新，否则插入到第一行
    void updateRecord(const AlarmRecord &rec);
    void clear();

    QString alarmIdAt(int row) const;
    AlarmRecord recordAt(int row) const;

private:
    int indexOf(const QString &alarmId) const;

    QVector<AlarmRecord> m_rows;
};

// 告警筛选代理：视图（活动/仅未确认/已恢复/全部）+ 设备 + 级别，组合过滤，保持模型“最新在前”顺序
class AlarmFilterProxyModel : public QSortFilterProxyModel
{
    Q_OBJECT
public:
    enum Mode {
        ModeActive = 0,  // 活动告警（Active + Acknowledged）
        ModeUnacked,     // 仅未确认（Active）
        ModeCleared,     // 已恢复
        ModeAll          // 全部
    };

    explicit AlarmFilterProxyModel(QObject *parent = nullptr);

    void setMode(Mode mode);
    void setDeviceFilter(const QString &deviceId);
    void setSeverityFilter(int severity); // -1 = 全部；否则 AlarmSeverity 的整数值

protected:
    bool filterAcceptsRow(int sourceRow, const QModelIndex &sourceParent) const override;

private:
    Mode    m_mode = ModeActive;
    QString m_device;
    int     m_severity = -1;
};

#endif // ALARMTABLEMODEL_H
