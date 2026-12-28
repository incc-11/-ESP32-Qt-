#ifndef MAINWINDOW_H
#define MAINWINDOW_H

#include <QMainWindow>

#include "core/types.h"

class QLabel;
class QPlainTextEdit;
class QThread;
class DeviceServer;

// 步骤2 主窗口：仍是日志窗口，但日志来自 NetThread 的解析结果与设备注册事件
class MainWindow : public QMainWindow
{
    Q_OBJECT
public:
    explicit MainWindow(quint16 port, QWidget *parent = nullptr);
    ~MainWindow() override;

private slots:
    void onListening(quint16 port);
    void onListenFailed(const QString &error);
    void onPeerConnected(const QString &peer);
    void onPeerDisconnected(const QString &peer);
    void onRawLine(const QString &peer, const QByteArray &line);
    void onBadFrame(const QString &peer, const QString &reason);
    void onDeviceOnline(const DeviceState &state);
    void onDeviceOffline(const QString &deviceId, const QString &reason);
    void onTelemetry(const TelemetryRecord &rec);
    void onSeqAnomaly(const QString &deviceId, const QString &kind, const QString &detail);
    void onUnknownDevice(const QString &deviceId);
    void onCountsChanged(int online, int total);
    void onNote(const QString &text);

private:
    void logLine(const QString &text);
    void refreshStatus();

    QThread *m_netThread = nullptr;
    DeviceServer *m_server = nullptr;
    QPlainTextEdit *m_log = nullptr;
    QLabel *m_status = nullptr;

    quint16 m_port = 0;
    int m_peers = 0;
    int m_online = 0;
    int m_total = 0;
    int m_frames = 0;
    int m_badFrames = 0;
};

#endif // MAINWINDOW_H
