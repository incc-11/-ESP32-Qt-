#include "logtablemodel.h"

#include <QColor>
#include <QDateTime>

namespace {

QString clockText(qint64 ms)
{
    return QDateTime::fromMSecsSinceEpoch(ms).toString(QStringLiteral("HH:mm:ss.zzz"));
}

QColor directionColor(LogDirection dir)
{
    switch (dir) {
    case LogDirection::Rx:  return QColor(0x1d, 0x4e, 0xd8); // 蓝：接收
    case LogDirection::Tx:  return QColor(0x0f, 0x76, 0x6e); // 青：发送
    case LogDirection::Sys: return QColor(0x4b, 0x55, 0x63); // 灰：系统
    }
    return QColor(0x4b, 0x55, 0x63);
}

QColor levelColor(LogLevel level)
{
    switch (level) {
    case LogLevel::Info:  return QColor(0x4b, 0x55, 0x63);
    case LogLevel::Ok:    return QColor(0x15, 0x80, 0x3d);
    case LogLevel::Warn:  return QColor(0xb4, 0x53, 0x09);
    case LogLevel::Error: return QColor(0xb9, 0x1c, 0x1c);
    }
    return QColor(0x4b, 0x55, 0x63);
}

} // namespace

LogTableModel::LogTableModel(QObject *parent)
    : QAbstractTableModel(parent)
{
    qRegisterMetaType<LogEntry>("LogEntry");
}

QString LogTableModel::directionText(LogDirection dir)
{
    switch (dir) {
    case LogDirection::Rx:  return QStringLiteral("接收");
    case LogDirection::Tx:  return QStringLiteral("发送");
    case LogDirection::Sys: return QStringLiteral("系统");
    }
    return QStringLiteral("系统");
}

QString LogTableModel::levelText(LogLevel level)
{
    switch (level) {
    case LogLevel::Info:  return QStringLiteral("信息");
    case LogLevel::Ok:    return QStringLiteral("成功");
    case LogLevel::Warn:  return QStringLiteral("警告");
    case LogLevel::Error: return QStringLiteral("错误");
    }
    return QStringLiteral("信息");
}

int LogTableModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : m_rows.size();
}

int LogTableModel::columnCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : ColCount;
}

LogEntry LogTableModel::entryAt(int row) const
{
    if (row < 0 || row >= m_rows.size())
        return LogEntry();
    return m_rows.at(row);
}

void LogTableModel::append(const LogEntry &entry)
{
    // 超限：一次性丢弃最旧的一批（避免满屏后每来一条都 beginRemoveRows 一次）
    if (m_rows.size() >= kMaxRows + kDropRows) {
        beginRemoveRows(QModelIndex(), 0, kDropRows - 1);
        m_rows.remove(0, kDropRows);
        endRemoveRows();
    }
    beginInsertRows(QModelIndex(), m_rows.size(), m_rows.size());
    m_rows.append(entry);
    endInsertRows();
}

void LogTableModel::appendBatch(const QVector<LogEntry> &entries)
{
    if (entries.isEmpty())
        return;
    if (entries.size() >= kMaxRows) {
        // 整批就超过上限：只保留最后 kMaxRows 条
        beginResetModel();
        m_rows = entries.mid(entries.size() - kMaxRows);
        endResetModel();
        return;
    }
    const int overflow = m_rows.size() + entries.size() - kMaxRows;
    if (overflow > 0) {
        beginRemoveRows(QModelIndex(), 0, overflow - 1);
        m_rows.remove(0, overflow);
        endRemoveRows();
    }
    beginInsertRows(QModelIndex(), m_rows.size(), m_rows.size() + entries.size() - 1);
    m_rows += entries;
    endInsertRows();
}

void LogTableModel::clear()
{
    beginResetModel();
    m_rows.clear();
    endResetModel();
}

QVariant LogTableModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() < 0 || index.row() >= m_rows.size())
        return QVariant();
    const LogEntry &e = m_rows.at(index.row());

    switch (role) {
    case EntryRole:  return QVariant::fromValue(e);
    case DirRole:    return static_cast<int>(e.direction);
    case LevelRole:  return static_cast<int>(e.level);
    case DeviceRole: return e.deviceId;
    case TypeRole:   return e.type;
    case MsRole:     return e.ms;

    case Qt::DisplayRole:
        switch (index.column()) {
        case ColTime:    return clockText(e.ms);
        case ColDir:     return directionText(e.direction);
        case ColLevel:   return levelText(e.level);
        case ColDevice:  return e.deviceId.isEmpty() ? QStringLiteral("—") : e.deviceId;
        case ColType:    return e.type;
        case ColSummary: return e.summary;
        case ColBytes:   return e.bytes > 0 ? QString::number(e.bytes) : QStringLiteral("—");
        default:         break;
        }
        break;

    case Qt::TextAlignmentRole:
        switch (index.column()) {
        case ColDir:
        case ColLevel:
            return static_cast<int>(Qt::AlignCenter);
        case ColBytes:
            return static_cast<int>(Qt::AlignRight | Qt::AlignVCenter);
        default:
            return static_cast<int>(Qt::AlignLeft | Qt::AlignVCenter);
        }

    case Qt::ForegroundRole:
        if (index.column() == ColDir)
            return directionColor(e.direction);
        if (index.column() == ColLevel)
            return levelColor(e.level);
        if (index.column() == ColSummary) {
            if (e.level == LogLevel::Error)
                return QColor(0xb9, 0x1c, 0x1c);
            if (e.level == LogLevel::Warn)
                return QColor(0x92, 0x40, 0x0e);
            if (e.level == LogLevel::Ok)
                return QColor(0x16, 0x65, 0x34);
        }
        if (index.column() == ColBytes || index.column() == ColTime)
            return QColor(0x6b, 0x72, 0x80);
        break;

    case Qt::BackgroundRole:
        // 错误行淡红、警告行淡黄，扫描日志时一眼定位；普通行返回空由视图交替底色处理
        if (e.level == LogLevel::Error)
            return QColor(0xfe, 0xf2, 0xf2);
        if (e.level == LogLevel::Warn)
            return QColor(0xff, 0xfb, 0xeb);
        break;

    case Qt::ToolTipRole:
        if (!e.raw.isEmpty())
            return QStringLiteral("%1\n%2").arg(e.summary, e.raw);
        return e.summary;

    default:
        break;
    }
    return QVariant();
}

QVariant LogTableModel::headerData(int section, Qt::Orientation orientation, int role) const
{
    if (orientation != Qt::Horizontal || role != Qt::DisplayRole)
        return QAbstractTableModel::headerData(section, orientation, role);
    switch (section) {
    case ColTime:    return QStringLiteral("时间");
    case ColDir:     return QStringLiteral("方向");
    case ColLevel:   return QStringLiteral("级别");
    case ColDevice:  return QStringLiteral("设备");
    case ColType:    return QStringLiteral("类型");
    case ColSummary: return QStringLiteral("摘要");
    case ColBytes:   return QStringLiteral("字节");
    default:         break;
    }
    return QVariant();
}

// ---------------- 代理 ----------------

LogFilterProxyModel::LogFilterProxyModel(QObject *parent)
    : QSortFilterProxyModel(parent)
{
}

void LogFilterProxyModel::setDirectionFilter(int direction)
{
    if (m_direction == direction)
        return;
    m_direction = direction;
    invalidateFilter();
}

void LogFilterProxyModel::setLevelFilter(int level)
{
    if (m_level == level)
        return;
    m_level = level;
    invalidateFilter();
}

void LogFilterProxyModel::setDeviceFilter(const QString &deviceId)
{
    if (m_device == deviceId)
        return;
    m_device = deviceId;
    invalidateFilter();
}

void LogFilterProxyModel::setKeyword(const QString &keyword)
{
    const QString kw = keyword.trimmed();
    if (m_keyword == kw)
        return;
    m_keyword = kw;
    invalidateFilter();
}

bool LogFilterProxyModel::filterAcceptsRow(int sourceRow, const QModelIndex &sourceParent) const
{
    Q_UNUSED(sourceParent)
    const LogTableModel *model = qobject_cast<const LogTableModel *>(sourceModel());
    if (!model)
        return true;
    const LogEntry e = model->entryAt(sourceRow);

    if (m_direction >= 0 && static_cast<int>(e.direction) != m_direction)
        return false;
    if (m_level >= 0 && static_cast<int>(e.level) != m_level)
        return false;
    if (!m_device.isEmpty() && e.deviceId != m_device)
        return false;
    if (!m_keyword.isEmpty()) {
        if (e.summary.contains(m_keyword, Qt::CaseInsensitive))
            return true;
        if (e.type.contains(m_keyword, Qt::CaseInsensitive))
            return true;
        if (e.deviceId.contains(m_keyword, Qt::CaseInsensitive))
            return true;
        if (e.raw.contains(m_keyword, Qt::CaseInsensitive))
            return true;
        return false;
    }
    return true;
}
