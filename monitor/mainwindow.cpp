#include "mainwindow.h"
#include "core/telemetrystore.h"
#include "model/devicetablemodel.h"
#include "net/deviceserver.h"
#include "ui/telemetrypanel.h"

#include <QDebug>
#include <QFontDatabase>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QItemSelectionModel>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QLabel>
#include <QPlainTextEdit>
#include <QSortFilterProxyModel>
#include <QSplitter>
#include <QStatusBar>
#include <QTableView>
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
    setWindowTitle(QStringLiteral("ESP32 多传感器监控终端 — Monitor"));
    resize(1440, 900);

    buildUi();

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
    connect(m_server, &DeviceServer::deviceUpdated, this, &MainWindow::onDeviceUpdated);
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

void MainWindow::buildUi()
{
    // ---- 数据层：遥测历史缓冲（主线程；NetThread 的 telemetryReceived 经队列连接写进来） ----
    m_store = new TelemetryStore(this);

    // ---- 顶部：实时监控面板（4 卡片 + 4 曲线），跟随表格选中行 ----
    m_panel = new TelemetryPanel(m_store, this);

    // ---- 下半部分左侧：设备表 ----
    m_model = new DeviceTableModel(this);

    m_proxy = new QSortFilterProxyModel(this);
    m_proxy->setSourceModel(m_model);
    m_proxy->setSortRole(DeviceTableModel::SortRole); // 排序列用数值键，避免 "9" 排在 "10" 后面
    m_proxy->setSortCaseSensitivity(Qt::CaseInsensitive);
    m_proxy->setDynamicSortFilter(true);

    m_table = new QTableView(this);
    m_table->setModel(m_proxy);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setSelectionMode(QAbstractItemView::SingleSelection);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->setAlternatingRowColors(true);
    m_table->setShowGrid(false);
    m_table->setWordWrap(false);
    m_table->setSortingEnabled(true); // 点击表头排序
    m_table->verticalHeader()->setVisible(false);
    m_table->verticalHeader()->setDefaultSectionSize(30);
    m_table->horizontalHeader()->setHighlightSections(false);
    m_table->horizontalHeader()->setStretchLastSection(true);
    m_table->setColumnWidth(DeviceTableModel::ColStatus, 78);
    m_table->setColumnWidth(DeviceTableModel::ColDeviceId, 112);
    m_table->setColumnWidth(DeviceTableModel::ColFw, 54);
    m_table->setColumnWidth(DeviceTableModel::ColSensors, 140);
    m_table->setColumnWidth(DeviceTableModel::ColPeer, 140);
    m_table->setColumnWidth(DeviceTableModel::ColLastSeq, 78);
    m_table->setColumnWidth(DeviceTableModel::ColLastSeen, 82);
    m_table->setColumnWidth(DeviceTableModel::ColNote, 180);
    // 默认按设备 ID 升序；用视图的 sortByColumn 才会在表头显示排序箭头
    m_table->sortByColumn(DeviceTableModel::ColDeviceId, Qt::AscendingOrder);

    // 选中行变化 -> 切换上方面板的设备
    connect(m_table->selectionModel(), &QItemSelectionModel::currentRowChanged,
            this, &MainWindow::onCurrentDeviceChanged);

    m_summary = new QLabel(this);
    m_summary->setObjectName(QStringLiteral("summaryLabel"));

    QLabel *title = new QLabel(QStringLiteral("设备列表"), this);
    title->setStyleSheet(QStringLiteral("font-size: 14px; font-weight: 600;"));
    QLabel *hint = new QLabel(QStringLiteral("点击表头排序 · 选中一行即切换上方实时监控 · 绿=在线 / 灰=离线"), this);
    hint->setObjectName(QStringLiteral("hintLabel"));

    QHBoxLayout *headerRow = new QHBoxLayout;
    headerRow->setContentsMargins(0, 0, 0, 0);
    headerRow->addWidget(title);
    headerRow->addSpacing(12);
    headerRow->addWidget(hint);
    headerRow->addStretch(1);
    headerRow->addWidget(m_summary);

    QWidget *tablePanel = new QWidget(this);
    QVBoxLayout *tableLayout = new QVBoxLayout(tablePanel);
    tableLayout->setContentsMargins(10, 8, 10, 8);
    tableLayout->setSpacing(6);
    tableLayout->addLayout(headerRow);
    tableLayout->addWidget(m_table, 1);

    // ---- 下半部分右侧：通信日志（步骤2 的日志窗口保留，便于对照原始报文） ----
    m_log = new QPlainTextEdit(this);
    m_log->setReadOnly(true);
    m_log->setMaximumBlockCount(3000);
    m_log->setLineWrapMode(QPlainTextEdit::NoWrap); // 报文一行一条，折行会看花
    m_log->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));

    QWidget *logPanel = new QWidget(this);
    QVBoxLayout *logLayout = new QVBoxLayout(logPanel);
    logLayout->setContentsMargins(10, 8, 10, 8);
    logLayout->setSpacing(6);
    QLabel *logTitle = new QLabel(QStringLiteral("通信日志"), logPanel);
    logTitle->setStyleSheet(QStringLiteral("font-size: 14px; font-weight: 600;"));
    logLayout->addWidget(logTitle);
    logLayout->addWidget(m_log, 1);

    QSplitter *bottomSplitter = new QSplitter(Qt::Horizontal, this);
    bottomSplitter->addWidget(tablePanel);
    bottomSplitter->addWidget(logPanel);
    bottomSplitter->setStretchFactor(0, 3);
    bottomSplitter->setStretchFactor(1, 2);
    bottomSplitter->setChildrenCollapsible(false);
    bottomSplitter->setSizes(QList<int>() << 840 << 560);

    QSplitter *splitter = new QSplitter(Qt::Vertical, this);
    splitter->addWidget(m_panel);
    splitter->addWidget(bottomSplitter);
    splitter->setStretchFactor(0, 5);
    splitter->setStretchFactor(1, 4);
    splitter->setChildrenCollapsible(false);
    splitter->setSizes(QList<int>() << 450 << 400);
    setCentralWidget(splitter);

    // 全局少量样式：只给提示文字降调，避免在浅色主题下看不清
    setStyleSheet(QStringLiteral(
        "QLabel#hintLabel, QLabel#summaryLabel { color: #6b7280; }"
        "QLabel#summaryLabel { padding: 2px 8px; border: 1px solid #d1d5db; border-radius: 4px; }"
        // 选中行明显上色：这样一眼能看出上方曲线属于哪台设备
        "QTableView { selection-background-color: #dbeafe; selection-color: #111827; }"
        "QTableView::item:selected { background: #dbeafe; color: #111827; }"));

    m_status = new QLabel(this);
    statusBar()->addPermanentWidget(m_status);
}

QString MainWindow::currentDeviceId() const
{
    if (!m_table || !m_table->selectionModel())
        return QString();
    const QModelIndex cur = m_table->selectionModel()->currentIndex();
    if (!cur.isValid())
        return QString();
    const QModelIndex src = m_proxy->mapToSource(cur);
    return m_model->deviceIdAt(src.row());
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
    const bool firstRow = (m_model->rowCount() == 0);
    m_model->applyState(state);
    m_panel->setDeviceOnline(state.deviceId, true);

    // 第一台设备上线后自动选中，监控面板随之显示这台设备
    if (firstRow && m_table->selectionModel() && !m_table->selectionModel()->hasSelection()) {
        if (m_proxy->rowCount() > 0)
            m_table->selectRow(0);
    }

    logLine(QStringLiteral("[online] %1  peer=%2  fw=%3  sensors=[%4]")
                .arg(state.deviceId, state.peer, state.fw,
                     state.sensors.join(QLatin1Char(','))));
}

void MainWindow::onDeviceOffline(const QString &deviceId, const QString &reason)
{
    m_model->setOffline(deviceId, reason);
    m_panel->setDeviceOnline(deviceId, false, reason);
    logLine(QStringLiteral("[offline] %1  原因：%2").arg(deviceId, reason));
}

void MainWindow::onDeviceUpdated(const DeviceState &state)
{
    // 仅刷新表格里的"最后活跃/最近序号"等列，不再写日志（心跳很频繁）
    m_model->applyState(state);
}

void MainWindow::onTelemetry(const TelemetryRecord &rec)
{
    // 先进历史缓冲（供曲线/卡片 200 ms 轮询），再写日志
    m_store->addRecord(rec);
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
    m_summary->setText(QStringLiteral("在线 %1 / 共 %2").arg(online).arg(total));
    refreshStatus();
}

void MainWindow::onNote(const QString &text)
{
    logLine(QStringLiteral("[note] %1").arg(text));
}

void MainWindow::onCurrentDeviceChanged(const QModelIndex &current, const QModelIndex &previous)
{
    Q_UNUSED(previous);
    if (!current.isValid()) {
        m_panel->setDevice(QString(), false);
        return;
    }
    const QModelIndex src = m_proxy->mapToSource(current);
    const DeviceState st = m_model->stateAt(src.row());
    const QString reason = st.online ? QString() : m_model->offlineReasonAt(src.row());
    m_panel->setDevice(st.deviceId, st.online, reason);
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
