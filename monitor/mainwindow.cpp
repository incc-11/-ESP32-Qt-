#include "mainwindow.h"
#include "net/deviceserver.h"

#include <QDebug>
#include <QFontDatabase>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QLabel>
#include <QPlainTextEdit>
#include <QStatusBar>
#include <QThread>
#include <QTime>
#include <QVBoxLayout>
#include <QWidget>

// 把 telemetry 的 payload 拼成 "temp=25.3 humi=48.2 light=320"（常用指标按固定顺序，其余字段跟在后面）
static QString formatPayload(const QJsonObject &o)
{
    static const QStringList kPreferred = {QStringLiteral("temp"), QStringLiteral("humi"),
                                           QStringLiteral("light"), QStringLiteral("co2")};
    QStringList keys = kPreferred;
    for (auto it = o.begin(); it != o.end(); ++it) {
        if (!keys.contains(it.key()))
            keys << it.key();
    }

    QStringList parts;
    for (const QString &k : keys) {
        if (!o.contains(k))
            continue;
        const QJsonValue v = o.value(k);
        QString s;
        if (v.isDouble())
            s = QString::number(v.toDouble());
        else if (v.isBool())
            s = v.toBool() ? QStringLiteral("true") : QStringLiteral("false");
        else if (v.isString())
            s = v.toString();
        else
            s = QString::fromUtf8(QJsonDocument(v.toObject()).toJson(QJsonDocument::Compact));
        parts << QStringLiteral("%1=%2").arg(k, s);
    }
    return parts.join(QLatin1Char(' '));
}

MainWindow::MainWindow(quint16 port, QWidget *parent)
    : QMainWindow(parent)
    , m_port(port)
{
    setWindowTitle(QStringLiteral("ESP32 多传感器监控终端 — Monitor（步骤2：NetThread 解析 + 设备注册/心跳）"));
    resize(960, 560);

    m_log = new QPlainTextEdit(this);
    m_log->setReadOnly(true);
    m_log->setMaximumBlockCount(3000);
    m_log->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    setCentralWidget(m_log);

    m_status = new QLabel(this);
    statusBar()->addPermanentWidget(m_status);

    // ---- 网络线程：QTcpServer / 分帧 / 解析 / 注册表 都在这个线程里，不阻塞界面 ----
    m_netThread = new QThread(this);
    m_netThread->setObjectName(QStringLiteral("NetThread"));

    m_server = new DeviceServer; // 不设 parent，才能 moveToThread
    m_server->moveToThread(m_netThread);

    connect(m_server, &DeviceServer::listening, this, &MainWindow::onListening);
    connect(m_server, &DeviceServer::listenFailed, this, &MainWindow::onListenFailed);
    connect(m_server, &DeviceServer::peerConnected, this, &MainWindow::onPeerConnected);
    connect(m_server, &DeviceServer::peerDisconnected, this, &MainWindow::onPeerDisconnected);
    connect(m_server, &DeviceServer::rawLine, this, &MainWindow::onRawLine);
    connect(m_server, &DeviceServer::badFrame, this, &MainWindow::onBadFrame);
    connect(m_server, &DeviceServer::deviceOnline, this, &MainWindow::onDeviceOnline);
    connect(m_server, &DeviceServer::deviceOffline, this, &MainWindow::onDeviceOffline);
    connect(m_server, &DeviceServer::telemetryReceived, this, &MainWindow::onTelemetry);
    connect(m_server, &DeviceServer::seqAnomaly, this, &MainWindow::onSeqAnomaly);
    connect(m_server, &DeviceServer::unknownDevice, this, &MainWindow::onUnknownDevice);
    connect(m_server, &DeviceServer::countsChanged, this, &MainWindow::onCountsChanged);
    connect(m_server, &DeviceServer::note, this, &MainWindow::onNote);

    // 线程启动后在网络线程内调用 start(port)
    connect(m_netThread, &QThread::started, m_server, [this, port] { m_server->start(port); });
    m_netThread->start();

    refreshStatus();
}

MainWindow::~MainWindow()
{
    if (m_netThread && m_netThread->isRunning()) {
        // 阻塞到网络线程执行完 shutdown（关闭监听与所有连接、停掉扫描定时器）
        QMetaObject::invokeMethod(m_server, "shutdown", Qt::BlockingQueuedConnection);
        m_netThread->quit();
        m_netThread->wait(3000);
    }
    delete m_server; // 线程已退出，安全释放（其子对象 QTcpServer/DeviceRegistry 一并释放）
    m_server = nullptr;
}

void MainWindow::logLine(const QString &text)
{
    qDebug().noquote() << text;
    m_log->appendPlainText(QStringLiteral("%1  %2")
                               .arg(QTime::currentTime().toString(QStringLiteral("HH:mm:ss")), text));
}

void MainWindow::onListening(quint16 port)
{
    logLine(QStringLiteral("[listen] 已监听 0.0.0.0:%1（NetThread），等待设备连接…").arg(port));
}

void MainWindow::onListenFailed(const QString &error)
{
    logLine(QStringLiteral("[listen] 监听失败：%1").arg(error));
}

void MainWindow::onPeerConnected(const QString &peer)
{
    ++m_peers;
    logLine(QStringLiteral("→ 设备接入 %1（等待 hello 注册）").arg(peer));
    refreshStatus();
}

void MainWindow::onPeerDisconnected(const QString &peer)
{
    if (m_peers > 0)
        --m_peers;
    logLine(QStringLiteral("← 设备断开 %1").arg(peer));
    refreshStatus();
}

void MainWindow::onRawLine(const QString &peer, const QByteArray &line)
{
    ++m_frames;
    logLine(QStringLiteral("[rx] %1 | %2").arg(peer, QString::fromUtf8(line)));
    refreshStatus();
}

void MainWindow::onBadFrame(const QString &peer, const QString &reason)
{
    ++m_badFrames;
    logLine(QStringLiteral("[bad] %1 | %2").arg(peer, reason));
    refreshStatus();
}

void MainWindow::onDeviceOnline(const DeviceState &state)
{
    logLine(QStringLiteral("[online] %1  peer=%2  fw=%3  sensors=[%4]")
                .arg(state.deviceId, state.peer, state.fw,
                     state.sensors.join(QLatin1Char(','))));
}

void MainWindow::onDeviceOffline(const QString &deviceId, const QString &reason)
{
    logLine(QStringLiteral("[offline] %1  原因：%2").arg(deviceId, reason));
}

void MainWindow::onTelemetry(const TelemetryRecord &rec)
{
    logLine(QStringLiteral("[data] %1  seq=%2  %3")
                .arg(rec.deviceId).arg(rec.seq).arg(formatPayload(rec.payload)));
}

void MainWindow::onSeqAnomaly(const QString &deviceId, const QString &kind, const QString &detail)
{
    logLine(QStringLiteral("[warn] 序号%1 %2：%3").arg(kind, deviceId, detail));
}

void MainWindow::onUnknownDevice(const QString &deviceId)
{
    logLine(QStringLiteral("[drop] 收到未注册设备 %1 的报文").arg(deviceId));
}

void MainWindow::onCountsChanged(int online, int total)
{
    m_online = online;
    m_total = total;
    refreshStatus();
}

void MainWindow::onNote(const QString &text)
{
    logLine(QStringLiteral("[note] %1").arg(text));
}

void MainWindow::refreshStatus()
{
    m_status->setText(QStringLiteral("监听 :%1 ｜ 连接 %2 ｜ 在线 %3/%4 ｜ 帧 %5 ｜ 非法 %6")
                          .arg(m_port)
                          .arg(m_peers)
                          .arg(m_online).arg(m_total)
                          .arg(m_frames)
                          .arg(m_badFrames));
}
