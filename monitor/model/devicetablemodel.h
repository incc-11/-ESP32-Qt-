#ifndef DEVICETABLEMODEL_H
#define DEVICETABLEMODEL_H

#include <QAbstractTableModel>
#include <QIcon>
#include <QString>
#include <QVector>

#include "core/types.h"

// 首页设备表模型：把 DeviceState 映射成 7 列表格，供 QTableView + QSortFilterProxyModel 使用。
// 只依赖 core/types.h，不连接网络、不访问界面控件，所有更新通过槽函数由 MainWindow 喂进来。
class DeviceTableModel : public QAbstractTableModel
{
    Q_OBJECT
public:
    enum Column {
        ColStatus = 0,  // 状态灯 + 在线/离线
        ColDeviceId,
        ColFw,
        ColSensors,
        ColPeer,
        ColLastSeq,
        ColLastSeen,
        ColNote,        // 离线原因（在线时为空）
        ColCount
    };

    enum Role {
        SortRole = Qt::UserRole + 1,  // 排序键：状态用 0/1，序号/时间用 qint64，其余用文本
        DeviceIdRole                  // 任意列都能取到 device_id
    };

    explicit DeviceTableModel(QObject *parent = nullptr);

    // QAbstractTableModel 接口
    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    int columnCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const override;
    QVariant headerData(int section, Qt::Orientation orientation,
                        int role = Qt::DisplayRole) const override;

public slots:
    // 上线 / 重复 hello / 活跃刷新（deviceOnline 与 deviceUpdated 都走这里）
    void applyState(const DeviceState &state);
    // 离线：保留行，状态灯变灰并记录原因，方便现场看到"刚掉线的设备"
    void setOffline(const QString &deviceId, const QString &reason);

public:
    int rowOf(const QString &deviceId) const;
    QString deviceIdAt(int row) const;
    DeviceState stateAt(int row) const;
    QString offlineReasonAt(int row) const;

private:
    struct Row {
        DeviceState state;
        QString offlineReason;
    };

    QString cellText(const Row &row, int column) const;

    QVector<Row> m_rows;
    QIcon m_iconOnline;
    QIcon m_iconOffline;
};

#endif // DEVICETABLEMODEL_H
