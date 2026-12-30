#include "alarmtablemodel.h"

#include "core/alarmmanager.h"

#include <QColor>
#include <QDateTime>
#include <QFont>

namespace {

QString clockText(qint64 ms)
{
    if (ms <= 0)
        return QStringLiteral("—");
    return QDateTime::fromMSecsSinceEpoch(ms).toString(QStringLiteral("HH:mm:ss"));
}

QString fullTimeText(qint64 ms)
{
    if (ms <= 0)
        return QStringLiteral("—");
    return QDateTime::fromMSecsSinceEpoch(ms).toString(QStringLiteral("yyyy-MM-dd HH:mm:ss.zzz"));
}

QColor stateColor(AlarmState state)
{
    switch (state) {
    case AlarmState::Active:       return QColor(0xb9, 0x1c, 0x1c); // 红：活动未确认
    case AlarmState::Acknowledged: return QColor(0xb4, 0x53, 0x09); // 琥珀：已确认仍活动
    case AlarmState::Cleared:      return QColor(0x6b, 0x72, 0x80); // 灰：已恢复
    }
    return QColor(0x11, 0x18, 0x27);
}

} // namespace

AlarmTableModel::AlarmTableModel(QObject *parent)
    : QAbstractTableModel(parent)
{
}

int AlarmTableModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : m_rows.size();
}

int AlarmTableModel::columnCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : ColCount;
}

int AlarmTableModel::indexOf(const QString &alarmId) const
{
    for (int i = 0; i < m_rows.size(); ++i) {
        if (m_rows.at(i).alarmId == alarmId)
            return i;
    }
    return -1;
}

QString AlarmTableModel::alarmIdAt(int row) const
{
    if (row < 0 || row >= m_rows.size())
        return QString();
    return m_rows.at(row).alarmId;
}

AlarmRecord AlarmTableModel::recordAt(int row) const
{
    if (row < 0 || row >= m_rows.size())
        return AlarmRecord();
    return m_rows.at(row);
}

QVariant AlarmTableModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() < 0 || index.row() >= m_rows.size())
        return QVariant();
    const AlarmRecord &rec = m_rows.at(index.row());

    switch (role) {
    case DeviceRole:   return rec.deviceId;
    case StateRole:    return static_cast<int>(rec.state);
    case SeverityRole: return static_cast<int>(rec.severity);
    case AlarmIdRole:  return rec.alarmId;
    case StartMsRole:  return rec.startedMs;

    case Qt::DisplayRole:
        switch (index.column()) {
        case ColState:     return AlarmManager::stateText(rec.state);
        case ColStarted:   return clockText(rec.startedMs);
        case ColDevice:    return rec.deviceId;
        case ColAlarm:     return rec.title;
        case ColSeverity:  return AlarmManager::severityText(rec.severity);
        case ColValue:     return AlarmManager::formatValue(rec.metric, rec.value, rec.hasValue);
        case ColPeak:      return rec.hasValue
                                      ? AlarmManager::valueWithUnit(rec.metric, rec.peak)
                                      : QStringLiteral("—");
        case ColThreshold: return AlarmManager::formatValue(rec.metric, rec.threshold,
                                                            rec.hasThreshold);
        case ColDuration: {
            const qint64 end = rec.endedMs > 0 ? rec.endedMs
                                               : QDateTime::currentMSecsSinceEpoch();
            return AlarmManager::formatDuration(end - rec.startedMs);
        }
        case ColAcked:     return clockText(rec.ackedMs);
        case ColEnded:     return clockText(rec.endedMs);
        case ColSource:    return AlarmManager::sourceText(rec.source);
        default:           break;
        }
        break;

    case Qt::ForegroundRole:
        if (index.column() == ColState)
            return stateColor(rec.state);
        if (index.column() == ColSeverity) {
            if (rec.state == AlarmState::Cleared)
                return QColor(0x6b, 0x72, 0x80);
            return rec.severity == AlarmSeverity::Critical ? QColor(0xb9, 0x1c, 0x1c)
                                                           : QColor(0xb4, 0x53, 0x09);
        }
        if (index.column() == ColDuration && rec.state != AlarmState::Cleared)
            return QColor(0x37, 0x41, 0x51);
        break;

    case Qt::FontRole:
        if (index.column() == ColState && rec.state == AlarmState::Active) {
            QFont f;
            f.setBold(true);
            return f;
        }
        break;

    case Qt::TextAlignmentRole:
        if (index.column() == ColValue || index.column() == ColPeak
            || index.column() == ColThreshold || index.column() == ColDuration) {
            return int(Qt::AlignVCenter | Qt::AlignRight);
        }
        if (index.column() == ColState || index.column() == ColSeverity)
            return int(Qt::AlignVCenter | Qt::AlignLeft);
        return int(Qt::AlignVCenter | Qt::AlignLeft);

    case Qt::ToolTipRole: {
        const QString head = QStringLiteral(
            "告警编号：%1\n设备：%2 · %3\n级别：%4 · 状态：%5\n来源：%6\n"
            "首次触发：%7\n确认时间：%8\n恢复时间：%9\n")
            .arg(rec.alarmId, rec.deviceId, rec.title,
                 AlarmManager::severityText(rec.severity),
                 AlarmManager::stateText(rec.state),
                 AlarmManager::sourceText(rec.source),
                 fullTimeText(rec.startedMs), fullTimeText(rec.ackedMs),
                 fullTimeText(rec.endedMs));
        const QString tail = QStringLiteral(
            "阈值：%1 · 当前值：%2 · 峰值：%3\n采样点数：%4\n说明：%5")
            .arg(AlarmManager::formatValue(rec.metric, rec.threshold, rec.hasThreshold),
                 AlarmManager::formatValue(rec.metric, rec.value, rec.hasValue),
                 rec.hasValue ? AlarmManager::valueWithUnit(rec.metric, rec.peak)
                              : QStringLiteral("—"))
            .arg(rec.samples)
            .arg(rec.message);
        return head + tail;
    }

    default:
        break;
    }
    return QVariant();
}

QVariant AlarmTableModel::headerData(int section, Qt::Orientation orientation, int role) const
{
    if (orientation != Qt::Horizontal || role != Qt::DisplayRole)
        return QAbstractTableModel::headerData(section, orientation, role);

    switch (section) {
    case ColState:     return QStringLiteral("状态");
    case ColStarted:   return QStringLiteral("开始");
    case ColDevice:    return QStringLiteral("设备");
    case ColAlarm:     return QStringLiteral("告警");
    case ColSeverity:  return QStringLiteral("级别");
    case ColValue:     return QStringLiteral("当前值");
    case ColPeak:      return QStringLiteral("峰值");
    case ColThreshold: return QStringLiteral("阈值");
    case ColDuration:  return QStringLiteral("持续");
    case ColAcked:     return QStringLiteral("确认");
    case ColEnded:     return QStringLiteral("恢复");
    case ColSource:    return QStringLiteral("来源");
    default:           break;
    }
    return QVariant();
}

void AlarmTableModel::setRecords(const QVector<AlarmRecord> &rows)
{
    beginResetModel();
    m_rows = rows;
    endResetModel();
}

void AlarmTableModel::addRecord(const AlarmRecord &rec)
{
    const int idx = indexOf(rec.alarmId);
    if (idx >= 0) {
        m_rows[idx] = rec;
        emit dataChanged(index(idx, 0), index(idx, ColCount - 1));
        return;
    }
    beginInsertRows(QModelIndex(), 0, 0);
    m_rows.prepend(rec);
    endInsertRows();
}

void AlarmTableModel::updateRecord(const AlarmRecord &rec)
{
    const int idx = indexOf(rec.alarmId);
    if (idx < 0) {
        addRecord(rec);
        return;
    }
    m_rows[idx] = rec;
    emit dataChanged(index(idx, 0), index(idx, ColCount - 1));
}

void AlarmTableModel::clear()
{
    if (m_rows.isEmpty())
        return;
    beginResetModel();
    m_rows.clear();
    endResetModel();
}

// ---------------- 筛选代理 ----------------

AlarmFilterProxyModel::AlarmFilterProxyModel(QObject *parent)
    : QSortFilterProxyModel(parent)
{
    setDynamicSortFilter(true);
}

void AlarmFilterProxyModel::setMode(Mode mode)
{
    if (m_mode == mode)
        return;
    m_mode = mode;
    invalidateFilter();
}

void AlarmFilterProxyModel::setDeviceFilter(const QString &deviceId)
{
    if (m_device == deviceId)
        return;
    m_device = deviceId;
    invalidateFilter();
}

void AlarmFilterProxyModel::setSeverityFilter(int severity)
{
    if (m_severity == severity)
        return;
    m_severity = severity;
    invalidateFilter();
}

bool AlarmFilterProxyModel::filterAcceptsRow(int sourceRow, const QModelIndex &sourceParent) const
{
    const QModelIndex idx = sourceModel()->index(sourceRow, 0, sourceParent);
    const int state = idx.data(AlarmTableModel::StateRole).toInt();
    const int severity = idx.data(AlarmTableModel::SeverityRole).toInt();
    const QString device = idx.data(AlarmTableModel::DeviceRole).toString();

    switch (m_mode) {
    case ModeActive:
        if (state == static_cast<int>(AlarmState::Cleared))
            return false;
        break;
    case ModeUnacked:
        if (state != static_cast<int>(AlarmState::Active))
            return false;
        break;
    case ModeCleared:
        if (state != static_cast<int>(AlarmState::Cleared))
            return false;
        break;
    case ModeAll:
    default:
        break;
    }
    if (!m_device.isEmpty() && device != m_device)
        return false;
    if (m_severity >= 0 && severity != m_severity)
        return false;
    return true;
}
