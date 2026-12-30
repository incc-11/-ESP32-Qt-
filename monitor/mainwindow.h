#ifndef MAINWINDOW_H
#define MAINWINDOW_H

#include <QMainWindow>
#include <QModelIndex>

#include "core/types.h"

class QLabel;
class QPlainTextEdit;
class QSortFilterProxyModel;
class QTabWidget;
class QTableView;
class QThread;
class AlarmCenterPage;
class AlarmManager;
class CommandManager;
class DeviceControlPage;
class DeviceServer;
class DeviceTableModel;
class HistoryPage;
class Storage;
class TelemetryPanel;
class TelemetryStore;

// 主窗口（步骤8 布局）：
//   顶部 QTabWidget：
//     - 实时监控：上 = 实时监控面板（4 卡片 + 4 曲线），下 = 设备表 | 通信日志
//     - 告警中心：本地规则（阈值+迟滞）与设备 event 双通道告警，确认/恢复、阈值展示、筛选
//     - 设备控制：下发采样周期/阈值，命令记录表（等待 ack / 成功 / 失败 / 超时）
//     - 历史数据：SQLite 历史查询（设备/时间筛选 + 导出 CSV）
//   状态栏右侧：告警徽标（活动/未确认）+ SQLite 状态灯 + 监听/帧统计；标题栏在开库成功后追加 "SQLite OK"
class MainWindow : public QMainWindow
{
    Q_OBJECT
public:
    explicit MainWindow(quint16 port, const QString &dbPath, QWidget *parent = nullptr);
    ~MainWindow() override;

    // 当前选中的设备（表格经过代理排序后要映射回源模型），无选中时返回空串
    QString currentDeviceId() const;

private slots:
    void onListening(quint16 port);
    void onListenFailed(const QString &error);
    void onPeerConnected(const QString &peer);
    void onPeerDisconnected(const QString &peer);
    void onRawLine(const QString &peer, const QByteArray &line);
    void onBadFrame(const QString &peer, const QString &reason);
    void onDeviceOnline(const DeviceState &state);
    void onDeviceOffline(const QString &deviceId, const QString &reason);
    void onDeviceUpdated(const DeviceState &state);
    void onTelemetry(const TelemetryRecord &rec);
    void onSeqAnomaly(const QString &deviceId, const QString &kind, const QString &detail);
    void onUnknownDevice(const QString &deviceId);
    void onCountsChanged(int online, int total);
    void onNote(const QString &text);
    void onCurrentDeviceChanged(const QModelIndex &current, const QModelIndex &previous);
    void onStorageOpened(bool ok, const QString &dbPath, const QString &error,
                         qint64 totalRows, const QStringList &devices);
    void onStorageTotal(qint64 totalRows);
    void onStorageError(const QString &message);
    void onExportFinished(bool ok, const QString &path, const QString &detail);
    void onRawTxLine(const QString &peer, const QByteArray &line);
    void onCommandQueued(const CommandRecord &rec);
    void onCommandFinished(const CommandRecord &rec);
    void onLateAck(const QString &cmdId, const QString &deviceId, bool ok, int code,
                   const QString &msg);
    void onDeviceEvent(const DeviceEvent &ev);
    void onAlarmTriggered(const AlarmRecord &rec);
    void onAlarmAcknowledged(const AlarmRecord &rec);
    void onAlarmRecovered(const AlarmRecord &rec);
    void onAlarmCountsChanged(int active, int unacked, int cleared);

private:
    void buildUi();
    void logLine(const QString &text);
    void refreshStatus();

    QThread *m_netThread = nullptr;
    DeviceServer *m_server = nullptr;
    QPlainTextEdit *m_log = nullptr;
    QLabel *m_status = nullptr;
    QLabel *m_summary = nullptr;
    QLabel *m_dbLabel = nullptr;
    QLabel *m_alarmLabel = nullptr;
    QTabWidget *m_tabs = nullptr;
    int m_alarmTab = -1;
    QTableView *m_table = nullptr;
    DeviceTableModel *m_model = nullptr;
    QSortFilterProxyModel *m_proxy = nullptr;
    TelemetryStore *m_store = nullptr;
    TelemetryPanel *m_panel = nullptr;
    Storage *m_storage = nullptr;
    HistoryPage *m_history = nullptr;
    CommandManager *m_commands = nullptr;
    DeviceControlPage *m_control = nullptr;
    AlarmManager *m_alarmManager = nullptr;
    AlarmCenterPage *m_alarmPage = nullptr;

    QString m_dbPath;
    quint16 m_port = 0;
    int m_peers = 0;
    int m_online = 0;
    int m_total = 0;
    int m_frames = 0;
    int m_badFrames = 0;
};

#endif // MAINWINDOW_H
