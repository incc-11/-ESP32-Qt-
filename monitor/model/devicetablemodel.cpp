#include "devicetablemodel.h"

#include <QColor>
#include <QDateTime>
#include <QPainter>
#include <QPixmap>

namespace {

// 16x16 的状态灯：外圈半透明光晕 + 实心圆 + 描边，抗锯齿绘制
QIcon makeLamp(const QColor &color)
{
    const int d = 16;
    QPixmap pm(d, d);
    pm.fill(Qt::transparent);

    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::HighQualityAntialiasing, true);

    QColor halo = color;
    halo.setAlpha(55);
    p.setPen(Qt::NoPen);
    p.setBrush(halo);
    p.drawEllipse(QRectF(0.5, 0.5, d - 1.0, d - 1.0));

    p.setBrush(color);
    p.setPen(QPen(color.darker(150), 1.0));
    p.drawEllipse(QRectF(3.5, 3.5, d - 7.0, d - 7.0));
    return QIcon(pm);
}

QString formatTime(qint64 ms)
{
    if (ms <= 0)
        return QStringLiteral("—");
    return QDateTime::fromMSecsSinceEpoch(ms).toString(QStringLiteral("HH:mm:ss"));
}

QString formatDateTime(qint64 ms)
{
    if (ms <= 0)
        return QStringLiteral("—");
    return QDateTime::fromMSecsSinceEpoch(ms).toString(QStringLiteral("yyyy-MM-dd HH:mm:ss.zzz"));
}

} // namespace

DeviceTableModel::DeviceTableModel(QObject *parent)
    : QAbstractTableModel(parent)
    , m_iconOnline(makeLamp(QColor(0x22, 0xc5, 0x5e)))
    , m_iconOffline(makeLamp(QColor(0x8b, 0x94, 0x9e)))
{
}

int DeviceTableModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : m_rows.size();
}

int DeviceTableModel::columnCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : ColCount;
}

QString DeviceTableModel::cellText(const Row &row, int column) const
{
    const DeviceState &st = row.state;
    switch (column) {
    case ColStatus:
        return st.online ? QStringLiteral("在线") : QStringLiteral("离线");
    case ColDeviceId:
        return st.deviceId;
    case ColFw:
        return st.fw.isEmpty() ? QStringLiteral("—") : st.fw;
    case ColSensors:
        return st.sensors.isEmpty() ? QStringLiteral("—") : st.sensors.join(QStringLiteral(","));
    case ColPeer:
        return st.peer.isEmpty() ? QStringLiteral("—") : st.peer;
    case ColLastSeq:
        return st.lastSeq >= 0 ? QString::number(st.lastSeq) : QStringLiteral("—");
    case ColLastSeen:
        return formatTime(st.lastSeenMs);
    case ColNote:
        return st.online ? QString() : row.offlineReason;
    default:
        return QString();
    }
}

QVariant DeviceTableModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() < 0 || index.row() >= m_rows.size())
        return QVariant();
    const Row &row = m_rows.at(index.row());
    const int col = index.column();

    switch (role) {
    case Qt::DisplayRole:
        return cellText(row, col);

    case Qt::DecorationRole:
        if (col == ColStatus)
            return row.state.online ? m_iconOnline : m_iconOffline;
        return QVariant();

    case Qt::ForegroundRole:
        // 调深一档，保证在默认浅色主题下也有足够对比度
        if (col == ColStatus)
            return row.state.online ? QColor(0x15, 0x80, 0x3d) : QColor(0x6b, 0x72, 0x80);
        return QVariant();

    case Qt::TextAlignmentRole:
        // 统一左对齐：状态列要让"灯 + 文字"紧挨着，居中时图标会被单独顶到最左
        return int(Qt::AlignVCenter | Qt::AlignLeft);

    case Qt::ToolTipRole:
        if (col == ColStatus) {
            if (row.state.online)
                return QStringLiteral("在线，最近活跃 %1").arg(formatDateTime(row.state.lastSeenMs));
            if (row.offlineReason.isEmpty())
                return QStringLiteral("离线");
            return QStringLiteral("离线原因：%1（最近活跃 %2）")
                .arg(row.offlineReason, formatDateTime(row.state.lastSeenMs));
        }
        if (col == ColSensors) {
            return row.state.sensors.isEmpty()
                       ? QStringLiteral("hello 未声明传感器")
                       : QStringLiteral("%1 路传感器：%2")
                             .arg(row.state.sensors.size())
                             .arg(row.state.sensors.join(QStringLiteral("、")));
        }
        if (col == ColLastSeen)
            return formatDateTime(row.state.lastSeenMs);
        if (col == ColNote)
            return row.state.online ? QStringLiteral("在线中") : row.offlineReason;
        if (col == ColDeviceId)
            return QStringLiteral("首次上线 %1").arg(formatDateTime(row.state.firstSeenMs));
        return QVariant();

    case SortRole:
        switch (col) {
        case ColStatus:
            return row.state.online ? 1 : 0;
        case ColLastSeq:
            return row.state.lastSeq;
        case ColLastSeen:
            return row.state.lastSeenMs;
        default:
            return cellText(row, col);
        }

    case DeviceIdRole:
        return row.state.deviceId;

    default:
        return QVariant();
    }
}

QVariant DeviceTableModel::headerData(int section, Qt::Orientation orientation, int role) const
{
    if (orientation != Qt::Horizontal || role != Qt::DisplayRole)
        return QAbstractTableModel::headerData(section, orientation, role);

    switch (section) {
    case ColStatus:   return QStringLiteral("状态");
    case ColDeviceId: return QStringLiteral("设备 ID");
    case ColFw:       return QStringLiteral("固件");
    case ColSensors:  return QStringLiteral("传感器");
    case ColPeer:     return QStringLiteral("对端地址");
    case ColLastSeq:  return QStringLiteral("最近序号");
    case ColLastSeen: return QStringLiteral("最后活跃");
    case ColNote:     return QStringLiteral("离线原因");
    default:          return QVariant();
    }
}

int DeviceTableModel::rowOf(const QString &deviceId) const
{
    for (int i = 0; i < m_rows.size(); ++i) {
        if (m_rows.at(i).state.deviceId == deviceId)
            return i;
    }
    return -1;
}

QString DeviceTableModel::deviceIdAt(int row) const
{
    if (row < 0 || row >= m_rows.size())
        return QString();
    return m_rows.at(row).state.deviceId;
}

DeviceState DeviceTableModel::stateAt(int row) const
{
    if (row < 0 || row >= m_rows.size())
        return DeviceState();
    return m_rows.at(row).state;
}

QString DeviceTableModel::offlineReasonAt(int row) const
{
    if (row < 0 || row >= m_rows.size())
        return QString();
    return m_rows.at(row).offlineReason;
}

void DeviceTableModel::applyState(const DeviceState &state)
{
    const int idx = rowOf(state.deviceId);
    if (idx < 0) {
        // 新设备第一次 hello：插入一行
        beginInsertRows(QModelIndex(), m_rows.size(), m_rows.size());
        Row row;
        row.state = state;
        m_rows.append(row);
        endInsertRows();
        return;
    }

    m_rows[idx].state = state;
    m_rows[idx].offlineReason.clear();
    emit dataChanged(index(idx, 0), index(idx, ColCount - 1));
}

void DeviceTableModel::setOffline(const QString &deviceId, const QString &reason)
{
    const int idx = rowOf(deviceId);
    if (idx < 0)
        return; // 未注册过的设备没有行，直接忽略
    m_rows[idx].state.online = false;
    m_rows[idx].offlineReason = reason;
    emit dataChanged(index(idx, 0), index(idx, ColCount - 1));
}
