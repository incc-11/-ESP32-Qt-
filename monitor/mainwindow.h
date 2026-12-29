#ifndef MAINWINDOW_H
#define MAINWINDOW_H

#include <QMainWindow>
#include <QModelIndex>

#include "core/types.h"

class QLabel;
class QPlainTextEdit;
class QSortFilterProxyModel;
class QTableView;
class QThread;
class DeviceServer;
class DeviceTableModel;
class TelemetryPanel;
class TelemetryStore;

// 主窗口（步骤5 布局）：
//   上：实时监控面板（4 数值卡片 + 4 张 QChart 曲线，跟随设备表选中行）
//   下：左 = 设备表（Model/View + 排序 + 状态灯），右 = 通信日志（对照原始报文）
class MainWindow : public QMainWindow
{
    Q_OBJECT
public:
    explicit MainWindow(quint16 port, QWidget *parent = nullptr);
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

private:
    void buildUi();
    void logLine(const QString &text);
    void refreshStatus();

    QThread *m_netThread = nullptr;
    DeviceServer *m_server = nullptr;
    QPlainTextEdit *m_log = nullptr;
    QLabel *m_status = nullptr;
    QLabel *m_summary = nullptr;
    QTableView *m_table = nullptr;
    DeviceTableModel *m_model = nullptr;
    QSortFilterProxyModel *m_proxy = nullptr;
    TelemetryStore *m_store = nullptr;
    TelemetryPanel *m_panel = nullptr;

    quint16 m_port = 0;
    int m_peers = 0;
    int m_online = 0;
    int m_total = 0;
    int m_frames = 0;
    int m_badFrames = 0;
};

#endif // MAINWINDOW_H
