#include "qualitytablemodel.h"

#include <QColor>
#include <QDateTime>
#include <QLocale>

namespace {

QColor kTextDefault(0x11, 0x18, 0x27);
QColor kTextGray(0x6b, 0x72, 0x80);
QColor kGreen(0x15, 0x80, 0x3d);
QColor kAmber(0xb4, 0x53, 0x09);
QColor kRed(0xb9, 0x1c, 0x1c);

QString grouped(int value)
{
    return QLocale(QLocale::Chinese).toString(static_cast<qlonglong>(value));
}

} // namespace

QualityTableModel::QualityTableModel(QObject *parent)
    : QAbstractTableModel(parent)
{
}

int QualityTableModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : m_rows.size();
}

int QualityTableModel::columnCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : ColCount;
}

void QualityTableModel::setDevices(const QVector<DeviceQuality> &rows, qint64 nowMs)
{
    // 设备集合不变时只做原位 dataChanged（保留排序/选中/悬停提示，避免每秒重置模型）
    bool sameIds = rows.size() == m_rows.size();
    if (sameIds) {
        for (int i = 0; i < rows.size(); ++i) {
            if (rows.at(i).deviceId != m_rows.at(i).deviceId) {
                sameIds = false;
                break;
            }
        }
    }
    if (sameIds) {
        m_rows = rows;
        m_nowMs = nowMs;
        if (!m_rows.isEmpty())
            emit dataChanged(index(0, 0), index(m_rows.size() - 1, ColCount - 1));
        return;
    }
    beginResetModel();
    m_rows = rows;
    m_nowMs = nowMs;
    endResetModel();
}

void QualityTableModel::clear()
{
    beginResetModel();
    m_rows.clear();
    endResetModel();
}

QString QualityTableModel::deviceAt(int row) const
{
    if (row < 0 || row >= m_rows.size())
        return QString();
    return m_rows.at(row).deviceId;
}

QString QualityTableModel::relativeTime(qint64 deltaMs)
{
    if (deltaMs < 0)
        deltaMs = 0;
    const qint64 sec = deltaMs / 1000;
    if (sec < 1)
        return QStringLiteral("刚刚");
    if (sec < 60)
        return QStringLiteral("%1 秒前").arg(sec);
    if (sec < 3600)
        return QStringLiteral("%1 分钟前").arg(sec / 60);
    if (sec < 86400)
        return QStringLiteral("%1 小时前").arg(sec / 3600);
    return QStringLiteral("%1 天前").arg(sec / 86400);
}

QVariant QualityTableModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() < 0 || index.row() >= m_rows.size())
        return QVariant();
    const DeviceQuality &d = m_rows.at(index.row());
    const bool hasTelemetry = d.telemetryTotal() > 0;

    if (role == DeviceRole)
        return d.deviceId;

    if (role == SortRole) {
        switch (index.column()) {
        case ColDevice:     return d.deviceId;
        case ColStatus:     return d.online ? 1 : 0;
        case ColRx:         return d.rxFrames;
        case ColTx:         return d.txFrames;
        case ColRxBytes:    return d.rxBytes;
        case ColLossRate:   return d.lossRate();
        case ColLost:       return d.seqLost;
        case ColDup:        return d.seqDup;
        case ColOutOfOrder: return d.seqOutOfOrder;
        case ColBad:        return d.badFrames;
        case ColReconnect:  return d.reconnects();
        case ColOffline:    return d.offlineCount;
        case ColRtt:        return d.rttCount > 0 ? d.avgRttMs() : -1.0;
        case ColLastSeen:   return d.lastActiveMs;
        default:            break;
        }
        return QVariant();
    }

    switch (role) {
    case Qt::DisplayRole:
        switch (index.column()) {
        case ColDevice:     return d.deviceId;
        case ColStatus:     return d.online ? QStringLiteral("在线") : QStringLiteral("离线");
        case ColRx:         return grouped(d.rxFrames);
        case ColTx:         return grouped(d.txFrames);
        case ColRxBytes:    return QualityStats::formatBytes(d.rxBytes);
        case ColLossRate:
            return hasTelemetry ? QualityStats::formatPercent(d.lossRate())
                                : QStringLiteral("—");
        case ColLost:       return QString::number(d.seqLost);
        case ColDup:        return QString::number(d.seqDup);
        case ColOutOfOrder: return QString::number(d.seqOutOfOrder);
        case ColBad:        return QString::number(d.badFrames);
        case ColReconnect:  return QString::number(d.reconnects());
        case ColOffline:    return QString::number(d.offlineCount);
        case ColRtt:
            return d.rttCount > 0 ? QStringLiteral("%1 ms").arg(d.avgRttMs(), 0, 'f', 1)
                                  : QStringLiteral("—");
        case ColLastSeen:
            return d.lastActiveMs > 0 ? relativeTime(m_nowMs - d.lastActiveMs)
                                      : QStringLiteral("—");
        default:            break;
        }
        break;

    case Qt::TextAlignmentRole:
        switch (index.column()) {
        case ColStatus:
            return static_cast<int>(Qt::AlignCenter);
        case ColDevice:
        case ColLastSeen:
            return static_cast<int>(Qt::AlignLeft | Qt::AlignVCenter);
        default:
            return static_cast<int>(Qt::AlignRight | Qt::AlignVCenter);
        }

    case Qt::ForegroundRole:
        switch (index.column()) {
        case ColStatus:
            return d.online ? kGreen : kTextGray;
        case ColLossRate:
            if (!hasTelemetry)
                return kTextGray;
            if (d.seqLost == 0)
                return kGreen;
            return d.lossRate() >= 0.05 ? kRed : kAmber;
        case ColLost:
            return d.seqLost > 0 ? kAmber : kTextGray;
        case ColDup:
            return d.seqDup > 0 ? kAmber : kTextGray;
        case ColOutOfOrder:
            return d.seqOutOfOrder > 0 ? kAmber : kTextGray;
        case ColBad:
            return d.badFrames > 0 ? kRed : kTextGray;
        case ColReconnect:
            return d.reconnects() > 0 ? kAmber : kTextGray;
        case ColOffline:
            return d.offlineCount > 0 ? kAmber : kTextGray;
        case ColRtt:
            if (d.rttCount == 0)
                return kTextGray;
            return d.avgRttMs() > 500.0 ? kAmber : kGreen;
        case ColLastSeen:
            return kTextGray;
        default:
            return kTextDefault;
        }

    case Qt::ToolTipRole: {
        QString tip = QStringLiteral("%1 · %2\n"
                                     "会话 %3 次（重连 %4） · 掉线 %5 次（其中心跳超时 %6 次）\n"
                                     "收帧 %7（遥测 %8 / 心跳 %9 / 事件 %10 / 应答 %11）· 收字节 %12\n"
                                     "发帧 %13 · 发字节 %14 · 异常帧 %15\n"
                                     "序号完整性：收到 %16 + 丢失 %17 = 应到 %18，丢包率 %19\n"
                                     "序号重复 %20 · 乱序 %21")
                          .arg(d.deviceId, d.online ? QStringLiteral("在线") : QStringLiteral("离线"))
                          .arg(d.sessions).arg(d.reconnects())
                          .arg(d.offlineCount).arg(d.timeoutOffline)
                          .arg(grouped(d.rxFrames)).arg(grouped(d.telemetry)).arg(grouped(d.heartbeat))
                          .arg(grouped(d.events)).arg(grouped(d.ackFrames))
                          .arg(QualityStats::formatBytes(d.rxBytes))
                          .arg(grouped(d.txFrames)).arg(QualityStats::formatBytes(d.txBytes))
                          .arg(grouped(d.badFrames))
                          .arg(grouped(d.telemetry)).arg(grouped(d.seqLost)).arg(grouped(d.telemetryTotal()))
                          .arg(hasTelemetry ? QualityStats::formatPercent(d.lossRate())
                                            : QStringLiteral("—"))
                          .arg(d.seqDup).arg(d.seqOutOfOrder);
        if (d.rttCount > 0) {
            tip += QStringLiteral("\n命令时延：平均 %1 ms · 最近 %2 ms · 最大 %3 ms（%4 次 ack）")
                       .arg(d.avgRttMs(), 0, 'f', 1)
                       .arg(d.rttLastMs)
                       .arg(d.rttMaxMs)
                       .arg(d.rttCount);
        } else {
            tip += QStringLiteral("\n命令时延：尚未收到 ack");
        }
        return tip;
    }

    default:
        break;
    }
    return QVariant();
}

QVariant QualityTableModel::headerData(int section, Qt::Orientation orientation, int role) const
{
    if (orientation != Qt::Horizontal || role != Qt::DisplayRole)
        return QAbstractTableModel::headerData(section, orientation, role);
    switch (section) {
    case ColDevice:     return QStringLiteral("设备");
    case ColStatus:     return QStringLiteral("状态");
    case ColRx:         return QStringLiteral("收帧");
    case ColTx:         return QStringLiteral("发帧");
    case ColRxBytes:    return QStringLiteral("收字节");
    case ColLossRate:   return QStringLiteral("丢包率");
    case ColLost:       return QStringLiteral("丢失");
    case ColDup:        return QStringLiteral("重复");
    case ColOutOfOrder: return QStringLiteral("乱序");
    case ColBad:        return QStringLiteral("异常");
    case ColReconnect:  return QStringLiteral("重连");
    case ColOffline:    return QStringLiteral("掉线");
    case ColRtt:        return QStringLiteral("平均时延");
    case ColLastSeen:   return QStringLiteral("最近活跃");
    default:            break;
    }
    return QVariant();
}
