#ifndef MAINWINDOW_H
#define MAINWINDOW_H

#include <QMainWindow>

class QLabel;
class QPlainTextEdit;
class TcpLineReceiver;

// 步骤1 主窗口：只做"监听 + 打印收到的行"
// 收到的原始行通过 qDebug 输出（[rx]），同时显示在窗口文本区，便于演示与截图。
class MainWindow : public QMainWindow
{
    Q_OBJECT
public:
    explicit MainWindow(quint16 port, QWidget *parent = nullptr);

private slots:
    void onPeerConnected(const QString &peer);
    void onPeerDisconnected(const QString &peer);
    void onLineReceived(const QString &peer, const QByteArray &line);
    void onBadFrame(const QString &peer, const QString &reason);

private:
    void appendLog(const QString &text);
    void refreshStatus();

    TcpLineReceiver *m_receiver = nullptr;
    QPlainTextEdit *m_log = nullptr;
    QLabel *m_status = nullptr;
    quint16 m_port = 0;
    int m_validLines = 0;
    int m_badFrames = 0;
};

#endif // MAINWINDOW_H
