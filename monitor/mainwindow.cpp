#include "mainwindow.h"
#include "net/tcplinereceiver.h"
#include "protocol.h"

#include <QDebug>
#include <QFontDatabase>
#include <QLabel>
#include <QPlainTextEdit>
#include <QStatusBar>
#include <QTime>
#include <QVBoxLayout>
#include <QWidget>

MainWindow::MainWindow(quint16 port, QWidget *parent)
    : QMainWindow(parent)
    , m_port(port)
{
    setWindowTitle(QStringLiteral("ESP32 多传感器监控终端 — Monitor（步骤1：监听 + 报文回显）"));
    resize(880, 520);

    m_log = new QPlainTextEdit(this);
    m_log->setReadOnly(true);
    m_log->setMaximumBlockCount(2000);
    m_log->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    setCentralWidget(m_log);

    m_status = new QLabel(this);
    statusBar()->addPermanentWidget(m_status);

    m_receiver = new TcpLineReceiver(this);
    connect(m_receiver, &TcpLineReceiver::peerConnected, this, &MainWindow::onPeerConnected);
    connect(m_receiver, &TcpLineReceiver::peerDisconnected, this, &MainWindow::onPeerDisconnected);
    connect(m_receiver, &TcpLineReceiver::lineReceived, this, &MainWindow::onLineReceived);
    connect(m_receiver, &TcpLineReceiver::badFrame, this, &MainWindow::onBadFrame);

    QString err;
    if (!m_receiver->listen(port, &err)) {
        qCritical().noquote() << QStringLiteral("[listen] 监听 %1 端口失败：%2").arg(port).arg(err);
        appendLog(QStringLiteral("✗ 监听 0.0.0.0:%1 失败：%2").arg(port).arg(err));
        statusBar()->showMessage(QStringLiteral("监听失败"), 0);
    } else {
        qInfo().noquote() << QStringLiteral("[listen] 已监听 0.0.0.0:%1，等待设备连接…").arg(port);
        appendLog(QStringLiteral("✓ 已监听 0.0.0.0:%1，等待设备连接…").arg(port));
    }
    refreshStatus();
}

void MainWindow::onPeerConnected(const QString &peer)
{
    qInfo().noquote() << QStringLiteral("[conn] 设备接入 %1").arg(peer);
    appendLog(QStringLiteral("→ 设备接入 %1").arg(peer));
    refreshStatus();
}

void MainWindow::onPeerDisconnected(const QString &peer)
{
    qInfo().noquote() << QStringLiteral("[conn] 设备断开 %1").arg(peer);
    appendLog(QStringLiteral("← 设备断开 %1").arg(peer));
    refreshStatus();
}

void MainWindow::onLineReceived(const QString &peer, const QByteArray &line)
{
    const QString text = QString::fromUtf8(line);

    // ① 打印原始行
    qDebug().noquote() << QStringLiteral("[rx] %1 | %2").arg(peer, text);

    // ② 用 common/protocol 解析，验证公共协议模块可用
    const Protocol::ParseResult r = Protocol::parseLine(line);
    if (r.ok) {
        ++m_validLines;
        qDebug().noquote() << QStringLiteral("     [ok] type=%1 device_id=%2 seq=%3")
                                  .arg(Protocol::typeName(r.frame.type), r.frame.deviceId)
                                  .arg(r.frame.seq);
        appendLog(QStringLiteral("[rx] %1 | %2").arg(peer, text));
        appendLog(QStringLiteral("     ↳ 解析成功：type=%1  device_id=%2  seq=%3")
                      .arg(Protocol::typeName(r.frame.type), r.frame.deviceId)
                      .arg(r.frame.seq));
    } else {
        ++m_badFrames;
        qDebug().noquote() << QStringLiteral("     [bad] %1").arg(r.error);
        appendLog(QStringLiteral("[rx] %1 | %2").arg(peer, text));
        appendLog(QStringLiteral("     ↳ 解析失败：%1").arg(r.error));
    }
    refreshStatus();
}

void MainWindow::onBadFrame(const QString &peer, const QString &reason)
{
    ++m_badFrames;
    qDebug().noquote() << QStringLiteral("[bad] %1 | %2").arg(peer, reason);
    appendLog(QStringLiteral("✗ %1 | %2").arg(peer, reason));
    refreshStatus();
}

void MainWindow::appendLog(const QString &text)
{
    m_log->appendPlainText(QStringLiteral("%1  %2")
                               .arg(QTime::currentTime().toString(QStringLiteral("HH:mm:ss")), text));
}

void MainWindow::refreshStatus()
{
    m_status->setText(QStringLiteral("监听 0.0.0.0:%1 ｜ 连接 %2 ｜ 有效行 %3 ｜ 非法帧 %4")
                          .arg(m_port)
                          .arg(m_receiver->connectionCount())
                          .arg(m_validLines)
                          .arg(m_badFrames));
}
