#ifndef HISTORYTABLEMODEL_H
#define HISTORYTABLEMODEL_H

#include <QAbstractTableModel>
#include <QVector>

#include "core/types.h"

// 历史数据表模型：只读、扁平，一次性装入一次查询结果（最新在前）
//   - 缺失指标显示 "—"（灰色），与真实的 0 区分开；CSV 导出时留空
//   - 悬停显示原始 payload JSON，便于对照入库结果是否与收到的报文一致
class HistoryTableModel : public QAbstractTableModel
{
    Q_OBJECT
public:
    enum Column {
        ColRecvTime = 0, // 监控端接收时间（本地时钟）
        ColDevTime,      // 设备上报的 ts
        ColDevice,
        ColSeq,
        ColTemp,
        ColHumi,
        ColLight,
        ColCo2,
        ColumnCount
    };

    explicit HistoryTableModel(QObject *parent = nullptr);

    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    int columnCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const override;
    QVariant headerData(int section, Qt::Orientation orientation,
                        int role = Qt::DisplayRole) const override;

    void setRows(const QVector<TelemetryRow> &rows);
    void clear();
    const QVector<TelemetryRow> &rows() const { return m_rows; }

    // 取某行某指标的格式化文本（CSV 导出与表格共用；无效指标返回空串）
    static QString metricText(const TelemetryRow &row, int field);

private:
    QVector<TelemetryRow> m_rows;
};

#endif // HISTORYTABLEMODEL_H
