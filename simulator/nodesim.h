#ifndef NODESIM_H
#define NODESIM_H

#include <QObject>
#include <QString>
#include <QStringList>
#include <QTcpSocket>
#include <QTimer>

#include "linebuffer.h"

class QJsonObject;

// 一个虚拟 ESP32 节点：一条独立的 QTcpSocket，按协议上报 hello / telemetry / heartbeat，
// 收到 cmd 后回 ack。数值用"随机游走 + 缓慢正弦 + 限幅"生成，不是纯 rand()。
class NodeSim : public QObject
{
    Q_OBJECT
public:
    enum class LinkState { Stopped, Connecting, Connected, WaitingRetry };

    // 每个节点的人设：决定基线、是否偏高、是否周期性断线
    struct Profile {
        QString deviceId;
        QString fw = QStringLiteral("1.0");
        double  tempBase = 24.0;    // 温度基线 ℃
        double  tempAmp = 2.0;      // 缓慢正弦幅值
        double  humiBase = 55.0;    // 湿度基线 %
        int     dropEverySec = 0;   // >0 时每隔这么多秒主动断线一次（演练掉线重连）
    };

    explicit NodeSim(const Profile &profile, QObject *parent = nullptr);

    // ---- 配置与生命周期 ----
    void start(const QString &host, quint16 port);
    void stop();
    void setAutoReconnect(bool on) { m_autoReconnect = on; }
    void setPeriodMs(int ms);           // 采样周期（界面或 cmd 均可改）
    int periodMs() const { return m_periodMs; }
    double tempHigh() const { return m_tempHigh; }
    double humiHigh() const { return m_humiHigh; }
    double co2High() const { return m_co2High; }

    // ---- 状态（界面读取）----
    QString deviceId() const { return m_profile.deviceId; }
    LinkState linkState() const { return m_linkState; }
    QString linkStateText() const;
    double temp() const { return m_temp; }
    double humi() const { return m_humi; }
    double light() const { return m_light; }
    double co2() const { return m_co2; }
    int telemetrySent() const { return m_telemetrySent; }
    int acksReceived() const { return m_acksReceived; }
    QString lastEvent() const { return m_lastEvent; }
    bool telemetryPaused() const { return m_pauseTelemetry; }
    bool heartbeatPaused() const { return m_pauseHeartbeat; }

    // ---- 故障注入（作用于下一次上报）----
    void injectBadJson();          // 发一行语法错误的 JSON
    void injectHalfPacket();       // 把下一帧拆成两段、间隔 300 ms 发出（测试半包拼接）
    void duplicateSeqNext();       // 下一个 telemetry 复用上一个 seq（测试重复序号）
    void dropNow();                // 立即断开连接（测试离线判定与重连）
    void setPauseTelemetry(bool on);
    void setPauseHeartbeat(bool on);
    void injectIgnoreAck();        // 下一次收到的 cmd 只记录不执行也不回 ack（测试监控端 3 s 超时）
    // 传感器故障演练（步骤8）：主动上报 event sensor_fault active / cleared（立即发送）
    void setSensorFault(bool on);
    bool sensorFault() const { return m_sensorFault; }

signals:
    void updated();                // 状态/数值变化（界面刷新一行）
    void log(const QString &text); // 文本日志

private slots:
    void onConnected();
    void onDisconnected();
    void onReadyRead();
    void onSocketError(QAbstractSocket::SocketError error);
    void onReconnectTimeout();
    void onSendTelemetry();
    void onSendHeartbeat();
    void onPeriodicDrop();

private:
    void ensureSocket();
    void connectToHost();
    void scheduleRetry();
    void setLinkState(LinkState st);
    void setLastEvent(const QString &text);
    void applyPeriod(int ms);
    void sendLine(const QByteArray &line);
    void handleLine(const QByteArray &line);
    void handleCmd(const QJsonObject &root);
    void stepData();
    void initData();
    double randUnit() const;       // [0,1)
    // 事件上报：event=threshold（越限/恢复，按自身阈值+回差）/ sensor_fault（故障注入）
    void sendEventFrame(const QString &event, const QString &state, const QString &level,
                        const QString &metric, bool hasValue, double value,
                        bool hasThreshold, double threshold, const QString &msg);
    void evalThresholdEvent(const QString &metric, double value, double high, double hyst,
                            double critMargin, bool &activeFlag);

    Profile m_profile;
    QTcpSocket *m_socket = nullptr;
    LineBuffer  m_rx;
    QTimer *m_telemetryTimer = nullptr;
    QTimer *m_heartbeatTimer = nullptr;
    QTimer *m_dropTimer = nullptr;       // 周期性断线演练
    QTimer *m_retryTimer = nullptr;      // 失败后 3 s 重连

    QString  m_host;
    quint16  m_port = 0;
    bool     m_running = false;
    bool     m_autoReconnect = true;
    int      m_periodMs = 1000;
    LinkState m_linkState = LinkState::Stopped;

    // 报文序号：telemetry 从 1 连续递增；heartbeat 单独计数（按协议不参与丢包统计）
    qint64 m_telSeq = 0;
    qint64 m_hbSeq = 0;

    // 故障注入的一次性标记
    bool m_badJsonOnce = false;
    bool m_halfPacketOnce = false;
    bool m_dupSeqOnce = false;
    bool m_ignoreAckOnce = false;
    bool m_pauseTelemetry = false;
    bool m_pauseHeartbeat = false;
    bool m_sensorFault = false;    // 传感器故障演练状态（手动开关，不随重连复位）

    // 设备侧阈值事件状态（步骤8）：每个指标只在越过/回落时各发一次 event，避免每帧刷屏
    qint64 m_eventSeq = 0;
    bool m_evtTempActive = false;
    bool m_evtHumiActive = false;
    bool m_evtCo2Active = false;

    // 告警阈值（步骤7 可由 cmd set_threshold 修改，步骤8 用于生成 event）
    double m_tempHigh = 35.0;
    double m_humiHigh = 80.0;
    double m_co2High = 1000.0;

    // 传感器数据与随机游走内部状态
    double m_temp = 24.0;
    double m_humi = 55.0;
    double m_light = 320.0;
    double m_co2 = 600.0;
    double m_tempWalk = 0.0;
    double m_humiWalk = 0.0;
    double m_co2Walk = 0.0;
    double m_phaseSec = 0.0;

    int m_telemetrySent = 0;
    int m_acksReceived = 0;
    QString m_lastEvent;
};

#endif // NODESIM_H
