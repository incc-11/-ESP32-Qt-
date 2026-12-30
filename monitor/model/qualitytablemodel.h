#ifndef QUALITYTABLEMODEL_H
#define QUALITYTABLEMODEL_H

#include <QAbstractTableModel>
#include <QVector>

#include "core/qualitystats.h"

// 设备通信质量表模型（步骤9）：每个设备一行，页面每秒调用 setDevices 刷新快照
//   丢包率 = 序号丢失 / (收到 telemetry + 丢失)；异常 = 归属到该设备的非法/异常帧；
//   重连 = 会话数 − 1；掉线 = 离线次数（含心跳超时，见 ToolTip）；平均时延 = 收到 ack 的命令往返均值
class QualityTableModel : public QAbstractTableModel
{
    Q_OBJECT
public:
    enum Column {
        ColDevice = 0,
        ColStatus,      // 在线 / 离线
        ColRx,          // 收帧（解析成功的帧数）
        ColTx,          // 发帧（cmd）
        ColRxBytes,     // 收字节
        ColLossRate,    // 丢包率（按序号缺口）
        ColLost,        // 丢失条数
        ColDup,         // 重复条数
        ColOutOfOrder,  // 乱序条数
        ColBad,         // 异常帧（归属到该设备）
        ColReconnect,   // 重连次数（会话数 − 1）
        ColOffline,     // 掉线次数
        ColRtt,         // 平均命令时延 ms
        ColLastSeen,    // 最近活跃（相对现在）
        ColCount
    };

    enum Role {
        SortRole = Qt::UserRole + 1, // 数值排序键
        DeviceRole
    };

    explicit QualityTableModel(QObject *parent = nullptr);

    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    int columnCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const override;
    QVariant headerData(int section, Qt::Orientation orientation,
                        int role = Qt::DisplayRole) const override;

    void setDevices(const QVector<DeviceQuality> &rows, qint64 nowMs);
    void clear();
    QString deviceAt(int row) const;
    static QString relativeTime(qint64 deltaMs);

private:
    QVector<DeviceQuality> m_rows;
    qint64 m_nowMs = 0;
};

#endif // QUALITYTABLEMODEL_H
