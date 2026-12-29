#include "commandlogmodel.h"

#include "core/commandmanager.h"

#include <QColor>
#include <QDateTime>
#include <QJsonDocument>

namespace {

QColor statusColor(CommandStatus status)
{
    switch (status) {
    case CommandStatus::Pending: return QColor(0xb4, 0x53, 0x09); // 琥珀
    case CommandStatus::Ok:      return QColor(0x15, 0x80, 0x3d); // 绿
    case CommandStatus::Error:
    case CommandStatus::Timeout:
    case CommandStatus::Failed:  return QColor(0xb9, 0x1c, 0x1c); // 红
    }
    return QColor(0x11, 0x18, 0x27);
}

} // namespace

CommandLogModel::CommandLogModel(QObject *parent)
    : QAbstractTableModel(parent)
{
}

int CommandLogModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : m_rows.size();
}

int CommandLogModel::columnCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : ColCount;
}

QString CommandLogModel::statusText(const CommandRecord &rec)
{
    switch (rec.status) {
    case CommandStatus::Pending:
        return CommandManager::statusText(rec.status);
    case CommandStatus::Ok:
        return QStringLiteral("成功");
    case CommandStatus::Error:
        return rec.code >= 0 ? QStringLiteral("失败 (code=%1)").arg(rec.code)
                             : QStringLiteral("失败");
    case CommandStatus::Timeout:
        return QStringLiteral("超时");
    case CommandStatus::Failed:
        return QStringLiteral("未发送");
    }
    return QString();
}

QString CommandLogModel::detailText(const CommandRecord &rec)
{
    const QString attemptPrefix = rec.attempt > 1
                                      ? QStringLiteral("第 %1 次尝试 · ").arg(rec.attempt)
                                      : QString();
    switch (rec.status) {
    case CommandStatus::Pending:
        return attemptPrefix + QStringLiteral("已发送，等待设备 ack");
    case CommandStatus::Ok:
        return attemptPrefix
               + (rec.message.isEmpty() ? QStringLiteral("设备已执行") : rec.message);
    case CommandStatus::Error:
        // 状态列已经显示 code，这里只写设备返回的原因，避免重复
        return attemptPrefix
               + (rec.message.isEmpty()
                      ? QStringLiteral("设备返回 error")
                      : rec.message);
    case CommandStatus::Timeout:
    case CommandStatus::Failed:
        return attemptPrefix + rec.message;
    }
    return QString();
}

QVariant CommandLogModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() < 0 || index.row() >= m_rows.size())
        return QVariant();
    const CommandRecord &rec = m_rows.at(index.row());

    switch (role) {
    case Qt::DisplayRole:
        switch (index.column()) {
        case ColTime:
            return QDateTime::fromMSecsSinceEpoch(rec.sentMs)
                .toString(QStringLiteral("HH:mm:ss.zzz"));
        case ColDevice:
            return rec.deviceId;
        case ColCommand:
            return CommandManager::commandTitle(rec.name);
        case ColParams:
            return CommandManager::formatParams(rec.name, rec.params);
        case ColStatus:
            return statusText(rec);
        case ColElapsed:
            return rec.finishedMs > 0
                       ? QStringLiteral("%1 ms").arg(rec.finishedMs - rec.sentMs)
                       : QStringLiteral("—");
        case ColDetail:
            return detailText(rec);
        default:
            break;
        }
        break;

    case Qt::ForegroundRole:
        if (index.column() == ColStatus)
            return statusColor(rec.status);
        // 失败原因也用红字；参数/设备等保持默认色
        if (index.column() == ColDetail && rec.status != CommandStatus::Pending
            && rec.status != CommandStatus::Ok) {
            return statusColor(rec.status);
        }
        if (index.column() == ColElapsed) {
            return rec.finishedMs > 0 ? QColor(0x37, 0x41, 0x51)
                                      : QColor(0x9c, 0xa3, 0xaf);
        }
        break;

    case Qt::TextAlignmentRole:
        if (index.column() == ColElapsed)
            return int(Qt::AlignVCenter | Qt::AlignRight);
        return int(Qt::AlignVCenter | Qt::AlignLeft);

    case Qt::ToolTipRole: {
        const QString raw = QString::fromUtf8(
            QJsonDocument(rec.params).toJson(QJsonDocument::Compact));
        return QStringLiteral("%1 · %2\n设备：%3\n尝试：第 %4 次\ncmd_id：%5\n参数：%6\n说明：%7")
            .arg(CommandManager::commandTitle(rec.name), rec.name, rec.deviceId)
            .arg(rec.attempt)
            .arg(rec.cmdId, raw, detailText(rec));
    }

    default:
        break;
    }
    return QVariant();
}

QVariant CommandLogModel::headerData(int section, Qt::Orientation orientation, int role) const
{
    if (orientation != Qt::Horizontal || role != Qt::DisplayRole)
        return QAbstractTableModel::headerData(section, orientation, role);

    switch (section) {
    case ColTime:    return QStringLiteral("时间");
    case ColDevice:  return QStringLiteral("设备");
    case ColCommand: return QStringLiteral("命令");
    case ColParams:  return QStringLiteral("参数");
    case ColStatus:  return QStringLiteral("状态");
    case ColElapsed: return QStringLiteral("耗时");
    case ColDetail:  return QStringLiteral("说明（ack.msg / 失败原因）");
    default:         break;
    }
    return QVariant();
}

int CommandLogModel::indexOf(const QString &cmdId) const
{
    for (int i = 0; i < m_rows.size(); ++i) {
        if (m_rows.at(i).cmdId == cmdId)
            return i;
    }
    return -1;
}

void CommandLogModel::addRecord(const CommandRecord &rec)
{
    beginInsertRows(QModelIndex(), 0, 0);
    m_rows.prepend(rec);
    endInsertRows();

    if (m_rows.size() > kMaxRows) {
        const int first = kMaxRows;
        const int last = m_rows.size() - 1;
        beginRemoveRows(QModelIndex(), first, last);
        m_rows.erase(m_rows.begin() + first, m_rows.end());
        endRemoveRows();
    }
}

void CommandLogModel::updateRecord(const CommandRecord &rec)
{
    const int row = indexOf(rec.cmdId);
    if (row < 0)
        return;
    m_rows[row] = rec;
    emit dataChanged(index(row, 0), index(row, ColCount - 1),
                     QVector<int>() << Qt::DisplayRole << Qt::ForegroundRole
                                    << Qt::ToolTipRole);
}

void CommandLogModel::clear()
{
    if (m_rows.isEmpty())
        return;
    beginResetModel();
    m_rows.clear();
    endResetModel();
}
