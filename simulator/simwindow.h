#ifndef SIMWINDOW_H
#define SIMWINDOW_H

#include <QMainWindow>
#include <QVector>

class QCheckBox;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;
class QSpinBox;
class QTableWidget;
class NodeSim;

// 模拟器主窗口：配置连接参数 → 启动 N 个虚拟节点；表格实时显示每个节点的连接状态与数值；
// 下方是故障注入按钮与日志区。所有网络行为都在 NodeSim 里，窗口只做展示与转发操作。
class SimWindow : public QMainWindow
{
    Q_OBJECT
public:
    // host 为空表示用界面默认值；port/nodes/periodMs 为 0 表示用默认值。
    // autoStart 为 true 时窗口显示后立即按这些参数启动所有节点（命令行 --start）。
    explicit SimWindow(const QString &host = QString(),
                       quint16 port = 0,
                       int nodes = 0,
                       int periodMs = 0,
                       bool autoStart = false,
                       QWidget *parent = nullptr);

private slots:
    void onStart();
    void onStopAll();
    void onNodeUpdated();
    void onLog(const QString &text);
    void onSelectionChanged();
    void onPeriodChanged(int ms);
    void onAutoReconnectToggled(bool on);

    void onInjectBadJson();
    void onInjectHalfPacket();
    void onInjectDupSeq();
    void onInjectDrop();
    void onTogglePauseTelemetry(bool on);
    void onTogglePauseHeartbeat(bool on);
    void onInjectIgnoreAck();
    void onToggleSensorFault(bool on);

private:
    void buildUi();
    void rebuildNodes(int count);
    void refreshRow(int row);
    NodeSim *selectedNode() const;
    void updateButtons();

    QLineEdit *m_host = nullptr;
    QSpinBox *m_port = nullptr;
    QSpinBox *m_count = nullptr;
    QSpinBox *m_period = nullptr;
    QCheckBox *m_autoReconnect = nullptr;
    QPushButton *m_btnStart = nullptr;
    QPushButton *m_btnStop = nullptr;
    QTableWidget *m_table = nullptr;
    QPlainTextEdit *m_log = nullptr;

    QPushButton *m_btnBadJson = nullptr;
    QPushButton *m_btnHalfPacket = nullptr;
    QPushButton *m_btnDupSeq = nullptr;
    QPushButton *m_btnDrop = nullptr;
    QPushButton *m_btnPauseTel = nullptr;
    QPushButton *m_btnPauseHb = nullptr;
    QPushButton *m_btnIgnoreAck = nullptr;
    QPushButton *m_btnSensorFault = nullptr;

    QVector<NodeSim *> m_nodes;
    bool m_running = false;
};

#endif // SIMWINDOW_H
