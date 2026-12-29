#include "historytablemodel.h"

#include "core/telemetrystore.h" // metricName / metricUnit / metricDecimals

#include <QColor>
#include <QDateTime>

namespace {

const QColor kMissingColor(0x9c, 0xa3, 0xaf); // 缺失值 "—" 的灰色（与正常值的默认前景色区分）

QString recvTimeShort(qint64 ms)
{
    return QDateTime::fromMSecsSinceEpoch(ms).toString(QStringLiteral("HH:mm:ss.zzz"));
}

QString recvTimeFull(qint64 ms)
{
    return QDateTime::fromMSecsSinceEpoch(ms).toString(QStringLiteral("yyyy-MM-dd HH:mm:ss.zzz"));
}

QString devTimeShort(qint64 sec)
{
    if (sec <= 0)
        return QStringLiteral("—");
    return QDateTime::fromSecsSinceEpoch(sec).toString(QStringLiteral("HH:mm:ss"));
}

QString devTimeFull(qint64 sec)
{
    if (sec <= 0)
        return QStringLiteral("—");
    return QDateTime::fromSecsSinceEpoch(sec).toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"));
}

bool isMetricColumn(int col)
{
    return col >= HistoryTableModel::ColTemp && col <= HistoryTableModel::ColCo2;
}

} // namespace

HistoryTableModel::HistoryTableModel(QObject *parent)
    : QAbstractTableModel(parent)
{
}

int HistoryTableModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : m_rows.size();
}

int HistoryTableModel::columnCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : ColumnCount;
}

QString HistoryTableModel::metricText(const TelemetryRow &row, int field)
{
    if (field < 0 || field >= FieldCount || !row.has(field))
        return QString();
    return QString::number(row.value[field], 'f', metricDecimals(field));
}

void HistoryTableModel::setRows(const QVector<TelemetryRow> &rows)
{
    beginResetModel();
    m_rows = rows;
    endResetModel();
}

void HistoryTableModel::clear()
{
    if (m_rows.isEmpty())
        return;
    beginResetModel();
    m_rows.clear();
    endResetModel();
}

QVariant HistoryTableModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() < 0 || index.row() >= m_rows.size())
        return QVariant();
    const TelemetryRow &r = m_rows.at(index.row());
    const int col = index.column();

    if (role == Qt::DisplayRole) {
        switch (col) {
        case ColRecvTime:
            return recvTimeShort(r.recvMs);
        case ColDevTime:
            return devTimeShort(r.devTsSec);
        case ColDevice:
            return r.deviceId;
        case ColSeq:
            return (r.seq >= 0) ? QString::number(r.seq) : QStringLiteral("—");
        case ColTemp:
            return r.has(FieldTemp) ? metricText(r, FieldTemp) : QStringLiteral("—");
        case ColHumi:
            return r.has(FieldHumi) ? metricText(r, FieldHumi) : QStringLiteral("—");
        case ColLight:
            return r.has(FieldLight) ? metricText(r, FieldLight) : QStringLiteral("—");
        case ColCo2:
            return r.has(FieldCo2) ? metricText(r, FieldCo2) : QStringLiteral("—");
        default:
            return QVariant();
        }
    }

    if (role == Qt::TextAlignmentRole) {
        if (isMetricColumn(col) || col == ColSeq)
            return static_cast<int>(Qt::AlignRight | Qt::AlignVCenter);
        return static_cast<int>(Qt::AlignLeft | Qt::AlignVCenter);
    }

    if (role == Qt::ForegroundRole) {
        bool missing = false;
        if (col == ColRecvTime)
            missing = (r.recvMs <= 0);
        else if (col == ColDevTime)
            missing = (r.devTsSec <= 0);
        else if (col == ColSeq)
            missing = (r.seq < 0);
        else if (isMetricColumn(col))
            missing = !r.has(col - ColTemp); // 列顺序与 TelemetryField 一致：ColTemp..ColCo2 对应 FieldTemp..FieldCo2
        if (missing)
            return kMissingColor;
        return QVariant();
    }

    if (role == Qt::ToolTipRole) {
        if (col == ColRecvTime)
            return QStringLiteral("接收时间（本地）：%1").arg(recvTimeFull(r.recvMs));
        if (col == ColDevTime)
            return QStringLiteral("设备时间（ts）：%1").arg(devTimeFull(r.devTsSec));
        if (!r.payload.isEmpty())
            return QStringLiteral("原始 payload：%1").arg(r.payload);
        return QVariant();
    }

    return QVariant();
}

QVariant HistoryTableModel::headerData(int section, Qt::Orientation orientation, int role) const
{
    if (orientation != Qt::Horizontal || role != Qt::DisplayRole)
        return QVariant();

    switch (section) {
    case ColRecvTime:
        return QStringLiteral("接收时间");
    case ColDevTime:
        return QStringLiteral("设备时间");
    case ColDevice:
        return QStringLiteral("设备");
    case ColSeq:
        return QStringLiteral("序号");
    case ColTemp:
    case ColHumi:
    case ColLight:
    case ColCo2: {
        const int field = section - ColTemp;
        return QStringLiteral("%1 (%2)").arg(metricName(field), metricUnit(field));
    }
    default:
        return QVariant();
    }
}
