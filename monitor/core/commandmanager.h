#ifndef COMMANDMANAGER_H
#define COMMANDMANAGER_H

#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QString>
#include <QVector>

#include "core/types.h"

class QTimer;

// 命令下发与应答配对（步骤7，运行在主线程）：
//   sendCommand() 校验参数与设备在线状态 -> 登记 cmd_id -> 发 sendRequested（主窗口转给 NetThread 实际写 socket）
//   收到 ack 后按 cmd_id + device_id 配对 -> commandFinished；3 s 未收到 ack 判超时
//   等待途中设备离线 -> 立刻失败，不必等满超时
// 命令名与参数范围集中定义在 specs()，界面、校验、文档共用一份口径。
class CommandManager : public QObject
{
    Q_OBJECT
public:
    struct ParamSpec {
        QString key;
        double  min;
        double  max;
        bool    integer;
        ParamSpec(const QString &k, double lo, double hi, bool intOnly)
            : key(k), min(lo), max(hi), integer(intOnly) {}
    };

    struct CommandSpec {
        QString name;
        QString title;
        QVector<ParamSpec> params;
        QString desc;
        CommandSpec(const QString &n, const QString &t, const QVector<ParamSpec> &p, const QString &d)
            : name(n), title(t), params(p), desc(d) {}
    };

    explicit CommandManager(QObject *parent = nullptr);

    // ---- 命令规格（与 docs/protocol.md 的表格一致）----
    static const QVector<CommandSpec> &specs();
    static const CommandSpec *findSpec(const QString &name);
    static bool validate(const QString &name, const QJsonObject &params, QString *error);
    static QString formatParams(const QString &name, const QJsonObject &params);
    static QString formatNumber(double v);
    static QString statusText(CommandStatus status);
    static QString commandTitle(const QString &name);

    void setTimeoutMs(int ms);
    int  timeoutMs() const { return m_timeoutMs; }

    // 设备在线状态（主窗口从在线/离线事件同步过来）
    void setDeviceOnline(const QString &deviceId, bool online);
    bool isDeviceOnline(const QString &deviceId) const { return m_online.value(deviceId, false); }

    // 发起一条命令：成功返回 cmd_id，失败返回空串并写 error（不发帧、不产生记录）
    QString sendCommand(const QString &deviceId, const QString &name,
                        const QJsonObject &params, QString *error = nullptr);
    // 重发上一条命令（人工重试）：沿用参数，attempt+1，使用新的 cmd_id
    QString resendLast(QString *error = nullptr);
    bool canResend() const;
    int  pendingCount() const { return m_pending.size(); }

public slots:
    void handleAck(const QString &cmdId, const QString &deviceId, bool ok, int code,
                   const QString &msg);
    void handleSendFailed(const QString &cmdId, const QString &deviceId, const QString &reason);

signals:
    // 请求主窗口把命令交给 NetThread 里的 DeviceServer 写 socket
    void sendRequested(const QString &cmdId, const QString &deviceId, const QString &name,
                       const QJsonObject &params);
    void commandQueued(const CommandRecord &rec);
    void commandFinished(const CommandRecord &rec);
    // 收到无法配对（不存在 / 已超时 / 设备不匹配）的 ack，只记录不改变任何命令状态
    void lateAck(const QString &cmdId, const QString &deviceId, bool ok, int code,
                 const QString &msg);
    void pendingChanged(int count);

private slots:
    void onTick();

private:
    QString enqueue(const QString &deviceId, const QString &name, const QJsonObject &params,
                    int attempt, QString *error);
    void finishPending(const QString &cmdId, CommandStatus status, int code, const QString &msg);
    void updateTimer();

    QHash<QString, CommandRecord> m_pending; // cmd_id -> 等待 ack 的命令
    QHash<QString, bool> m_online;           // device_id -> 是否在线
    QTimer *m_tick = nullptr;
    int m_timeoutMs = 3000;
    quint64 m_nextNum = 0;
    CommandRecord m_last;                    // 最近一次入队的命令（重发用）
};

#endif // COMMANDMANAGER_H
