#ifndef COMMANDLOGMODEL_H
#define COMMANDLOGMODEL_H

#include <QAbstractTableModel>
#include <QVector>

#include "core/types.h"

// 命令记录表模型（步骤7）：最新在上，等待 ack 的行在收到 ack/超时后原位刷新
class CommandLogModel : public QAbstractTableModel
{
    Q_OBJECT
public:
    enum Column {
        ColTime = 0,  // 下发时刻 HH:mm:ss.zzz
        ColDevice,
        ColCommand,   // 命令中文名
        ColParams,
        ColStatus,    // 等待 ack… / 成功 / 失败 / 超时 / 未发送
        ColElapsed,   // 从发出到 ack/超时的毫秒数
        ColDetail,    // ack.msg 或本地失败说明
        ColCount
    };

    static const int kMaxRows = 200;

    explicit CommandLogModel(QObject *parent = nullptr);

    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    int columnCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const override;
    QVariant headerData(int section, Qt::Orientation orientation,
                        int role = Qt::DisplayRole) const override;

    void addRecord(const CommandRecord &rec);
    void updateRecord(const CommandRecord &rec);
    void clear();

    static QString statusText(const CommandRecord &rec);
    static QString detailText(const CommandRecord &rec);

private:
    int indexOf(const QString &cmdId) const;

    QVector<CommandRecord> m_rows;
};

#endif // COMMANDLOGMODEL_H
