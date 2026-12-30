#include "mainwindow.h"
#include "core/alarmmanager.h"
#include "core/commandmanager.h"
#include "core/qualitystats.h"
#include "core/storage.h"
#include "core/telemetrystore.h"
#include "model/devicetablemodel.h"
#include "net/deviceserver.h"
#include "protocol.h"
#include "ui/alarmcenterpage.h"
#include "ui/commlogpage.h"
#include "ui/devicecontrolpage.h"
#include "ui/historypage.h"
#include "ui/telemetrypanel.h"

#include <QDateTime>
#include <QDebug>
#include <QDir>
#include <QFontDatabase>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QItemSelectionModel>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QLabel>
#include <QLocale>
#include <QPlainTextEdit>
#include <QSortFilterProxyModel>
#include <QSplitter>
#include <QStatusBar>
#include <QTabWidget>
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

// 构造一条系统类日志（连接/告警/命令/数据库/导出 …）：文本行与表格摘要相同
static LogEntry sysEntry(LogLevel level, const QString &deviceId, const QString &type,
                         const QString &text)
{
    LogEntry e;
    e.direction = LogDirection::Sys;
    e.level = level;
    e.deviceId = deviceId;
    e.type = type;
    e.summary = text;
    e.text = text;
    return e;
}

MainWindow::MainWindow(quint16 port, const QString &dbPath, QWidget *parent)
    : QMainWindow(parent)
    , m_dbPath(dbPath)
    , m_port(port)
{
    setWindowTitle(QStringLiteral("ESP32 多传感器监控终端 — Monitor"));
    resize(1440, 900);

    // 存储门面要在 buildUi 之前建好：历史页拿它发查询/接结果，主窗口接开库与进度信号
    m_storage = new Storage(this);
    // 命令管理器也在 buildUi 前建好：设备控制页直接连它的信号
    m_commands = new CommandManager(this);
    // 告警管理器（步骤8）：本地规则 + 设备事件；告警中心页、日志、SQLite 落库都接它
    m_alarmManager = new AlarmManager(this);
    // 通信质量统计（步骤9）：帧/字节/序号连续性/掉线/命令时延；通信日志页每秒读取
    m_quality = new QualityStats(this);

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

    // ---- 命令通道（步骤7）：CommandManager（主线程）<-> DeviceServer（NetThread） ----
    // 下发：CommandManager::sendRequested -> 在 NetThread 里调用 DeviceServer::sendCommand 写 socket
    connect(m_commands, &CommandManager::sendRequested, this,
            [this](const QString &cmdId, const QString &deviceId, const QString &name,
                   const QJsonObject &params) {
                DeviceServer *srv = m_server;
                if (!srv)
                    return;
                QMetaObject::invokeMethod(srv, [srv, cmdId, deviceId, name, params] {
                    srv->sendCommand(cmdId, deviceId, name, params);
                }, Qt::QueuedConnection);
            });
    connect(m_server, &DeviceServer::rawTxLine, this, &MainWindow::onRawTxLine);
    // 应答：NetThread 收到 ack -> 排队回主线程 -> CommandManager 按 cmd_id/device_id 配对
    connect(m_server, &DeviceServer::ackReceived, this,
            [this](const QString &cmdId, const QString &deviceId, bool ok, int code,
                   const QString &msg, qint64 tsSec) {
                Q_UNUSED(tsSec)
                m_commands->handleAck(cmdId, deviceId, ok, code, msg);
            });
    connect(m_server, &DeviceServer::commandSendFailed, this,
            [this](const QString &cmdId, const QString &deviceId, const QString &reason) {
                m_commands->handleSendFailed(cmdId, deviceId, reason);
            });
    connect(m_commands, &CommandManager::commandQueued, this, &MainWindow::onCommandQueued);
    connect(m_commands, &CommandManager::commandFinished, this, &MainWindow::onCommandFinished);
    connect(m_commands, &CommandManager::lateAck, this, &MainWindow::onLateAck);

    // ---- 告警（步骤8）：规则/设备事件 -> 日志 + 告警中心（页面自己连）+ SQLite 持久化 ----
    connect(m_server, &DeviceServer::eventReceived, this, &MainWindow::onDeviceEvent);
    connect(m_alarmManager, &AlarmManager::alarmTriggered, this, &MainWindow::onAlarmTriggered);
    connect(m_alarmManager, &AlarmManager::alarmAcknowledged, this, &MainWindow::onAlarmAcknowledged);
    connect(m_alarmManager, &AlarmManager::alarmRecovered, this, &MainWindow::onAlarmRecovered);
    connect(m_alarmManager, &AlarmManager::countsChanged, this, &MainWindow::onAlarmCountsChanged);
    connect(m_alarmManager, &AlarmManager::note, this, [this](const QString &text) {
        logEntry(sysEntry(LogLevel::Info, QString(), QStringLiteral("ALARM"),
                          QStringLiteral("[alarm] %1").arg(text)));
    });
    connect(m_alarmManager, &AlarmManager::historyLoaded, this,
            [this](int total, int closedStale) {
                logEntry(sysEntry(LogLevel::Info, QString(), QStringLiteral("ALARM"),
                                  QStringLiteral("[alarm] 历史告警：共 %1 条；其中 %2 条上次未恢复的活动告警已随监控端重启自动关闭")
                                      .arg(total).arg(closedStale)));
            });
    connect(m_alarmManager, &AlarmManager::alarmPersist, this, [this](const AlarmRecord &rec) {
        m_storage->saveAlarm(rec);
    });

    // ---- 存储线程：DBThread 里打开 SQLite；随后遥测经 Storage 合批入库 ----
    connect(m_storage, &Storage::opened, this, &MainWindow::onStorageOpened);
    connect(m_storage, &Storage::totalChanged, this, &MainWindow::onStorageTotal);
    connect(m_storage, &Storage::errorOccurred, this, &MainWindow::onStorageError);
    connect(m_storage, &Storage::alarmsLoaded, m_alarmManager, &AlarmManager::loadHistory);
    m_storage->start(dbPath);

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

    // 网络线程已停，不会再有新遥测进来：把缓冲里剩下的写库、关库、回收 DBThread
    if (m_storage)
        m_storage->shutdown();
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

    // ---- 设备控制页（步骤7：采样周期/阈值下发 + 命令记录）----
    m_control = new DeviceControlPage(m_commands, this);
    connect(m_control, &DeviceControlPage::notice, this,
            [this](const QString &text) {
                logEntry(sysEntry(LogLevel::Info, QString(), QStringLiteral("CMD"),
                                  QStringLiteral("[cmd] %1").arg(text)));
            });

    // ---- 告警中心页（步骤8：本地规则 + 设备事件双通道）----
    m_alarmPage = new AlarmCenterPage(m_alarmManager, this);

    // ---- 历史数据页（步骤6：SQLite 历史查询 + 导出 CSV）----
    m_history = new HistoryPage(m_storage, this);
    connect(m_history, &HistoryPage::exportFinished, this, &MainWindow::onExportFinished);

    // ---- 通信日志页（步骤9：结构化报文日志 + 通信质量统计）----
    m_commLog = new CommLogPage(m_quality, this);
    connect(m_commLog, &CommLogPage::notice, this, [this](const QString &text) {
        const LogLevel level = text.contains(QStringLiteral("失败")) ? LogLevel::Error : LogLevel::Ok;
        logEntry(sysEntry(level, QString(), QStringLiteral("EXPORT"),
                          QStringLiteral("[export] %1").arg(text)));
    });

    // ---- 顶部标签：实时监控 / 告警中心 / 设备控制 / 历史数据 / 通信日志 ----
    m_tabs = new QTabWidget(this);
    m_tabs->setObjectName(QStringLiteral("mainTabs"));
    m_tabs->setDocumentMode(true);
    m_tabs->addTab(splitter, QStringLiteral("实时监控"));
    m_alarmTab = m_tabs->addTab(m_alarmPage, QStringLiteral("告警中心"));
    m_tabs->addTab(m_control, QStringLiteral("设备控制"));
    m_tabs->addTab(m_history, QStringLiteral("历史数据"));
    m_tabs->addTab(m_commLog, QStringLiteral("通信日志"));
    setCentralWidget(m_tabs);
    // 切到历史页时按"现在"重算相对时间窗并刷新（实时页不需要处理）
    connect(m_tabs, &QTabWidget::currentChanged, this, [this](int index) {
        if (m_tabs->widget(index) == m_history)
            m_history->refreshNow();
    });

    // 全局少量样式：只给提示文字降调，避免在浅色主题下看不清
    setStyleSheet(QStringLiteral(
        "QLabel#hintLabel, QLabel#summaryLabel, QLabel#historyStatus, QLabel#dbInfoLabel, "
        "QLabel#filterLabel { color: #6b7280; }"
        "QLabel#summaryLabel { padding: 2px 8px; border: 1px solid #d1d5db; border-radius: 4px; }"
        // 选中行明显上色：这样一眼能看出上方曲线属于哪台设备
        "QTableView { selection-background-color: #dbeafe; selection-color: #111827; }"
        "QTableView::item:selected { background: #dbeafe; color: #111827; }"
        // 顶部标签页：简洁下划线风格
        "QTabWidget#mainTabs::pane { border: none; border-top: 1px solid #d1d5db; top: -1px; }"
        "QTabWidget#mainTabs QTabBar::tab { padding: 7px 20px; font-size: 13px; color: #4b5563;"
        "  background: transparent; border: none; border-bottom: 2px solid transparent; }"
        "QTabWidget#mainTabs QTabBar::tab:selected { color: #1d4ed8; font-weight: 600;"
        "  border-bottom: 2px solid #2563eb; }"
        "QTabWidget#mainTabs QTabBar::tab:hover:!selected { color: #111827; }"));

    // 状态栏：右起依次是监听/帧统计，再左边是 SQLite 状态（开库结果出来前显示"初始化"），最左是告警徽标
    m_alarmLabel = new QLabel(QStringLiteral("告警 无活动"), this);
    m_alarmLabel->setObjectName(QStringLiteral("alarmLabel"));
    m_alarmLabel->setStyleSheet(QStringLiteral(
        "color: #4b5563; background: #f3f4f6; border: 1px solid #d1d5db;"
        " border-radius: 4px; padding: 2px 8px;"));
    statusBar()->addPermanentWidget(m_alarmLabel);

    m_dbLabel = new QLabel(QStringLiteral("SQLite 初始化…"), this);
    m_dbLabel->setObjectName(QStringLiteral("dbLabel"));
    m_dbLabel->setStyleSheet(QStringLiteral(
        "color: #6b7280; padding: 2px 8px; border: 1px solid #d1d5db; border-radius: 4px;"));
    statusBar()->addPermanentWidget(m_dbLabel);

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

void MainWindow::logEntry(const LogEntry &entry)
{
    LogEntry e = entry;
    if (e.ms <= 0)
        e.ms = QDateTime::currentMSecsSinceEpoch();

    // 文本日志行与步骤2~8 保持完全一致：报文条目按 "[rx]/[tx] peer | 原始行" 还原
    QString line;
    if (e.direction == LogDirection::Rx)
        line = QStringLiteral("[rx] %1 | %2").arg(e.peer, e.raw);
    else if (e.direction == LogDirection::Tx)
        line = QStringLiteral("[tx] %1 | %2").arg(e.peer, e.raw);
    else
        line = e.text.isEmpty() ? e.summary : e.text;

    logLine(line);
    if (m_commLog)
        m_commLog->appendEntry(e);
}

void MainWindow::onListening(quint16 port)
{
    logEntry(sysEntry(LogLevel::Info, QString(), QStringLiteral("LISTEN"),
                      QStringLiteral("[listen] 已监听 0.0.0.0:%1（NetThread），等待设备连接…").arg(port)));
}

void MainWindow::onListenFailed(const QString &error)
{
    logEntry(sysEntry(LogLevel::Error, QString(), QStringLiteral("LISTEN"),
                      QStringLiteral("[listen] 监听失败：%1").arg(error)));
}

void MainWindow::onPeerConnected(const QString &peer)
{
    ++m_peers;
    logEntry(sysEntry(LogLevel::Info, QString(), QStringLiteral("SYS"),
                      QStringLiteral("→ 设备接入 %1（等待 hello 注册）").arg(peer)));
    refreshStatus();
}

void MainWindow::onPeerDisconnected(const QString &peer)
{
    if (m_peers > 0)
        --m_peers;
    m_peerDevice.remove(peer);
    logEntry(sysEntry(LogLevel::Info, QString(), QStringLiteral("SYS"),
                      QStringLiteral("← 设备断开 %1").arg(peer)));
    refreshStatus();
}

void MainWindow::onRawLine(const QString &peer, const QByteArray &line)
{
    ++m_frames;
    const int bytes = line.size() + 1; // 帧字节数含结尾 '\n'
    const Protocol::ParseResult r = Protocol::parseLine(line);

    LogEntry e;
    e.direction = LogDirection::Rx;
    e.level = LogLevel::Info;
    e.peer = peer;
    e.raw = QString::fromUtf8(line);
    e.bytes = bytes;

    if (r.ok) {
        const Protocol::Frame &f = r.frame;
        const QJsonObject &o = f.root;
        e.deviceId = f.deviceId;
        switch (f.type) {
        case Protocol::MsgType::Hello: {
            e.type = QStringLiteral("HELLO");
            const QJsonArray arr = o.value(QStringLiteral("sensors")).toArray();
            QStringList sensors;
            for (const QJsonValue &v : arr)
                sensors << v.toString();
            e.summary = QStringLiteral("fw=%1 sensors=[%2]")
                            .arg(o.value(QStringLiteral("fw")).toString(),
                                 sensors.join(QLatin1Char(',')));
            m_quality->recordHello(f.deviceId, bytes);
            break;
        }
        case Protocol::MsgType::Telemetry: {
            e.type = QStringLiteral("TELEMETRY");
            e.summary = QStringLiteral("seq=%1 %2")
                            .arg(f.seq)
                            .arg(formatPayload(o.value(QStringLiteral("payload")).toObject()));
            m_quality->recordTelemetry(f.deviceId, f.seq, bytes);
            break;
        }
        case Protocol::MsgType::Heartbeat: {
            e.type = QStringLiteral("HEARTBEAT");
            e.summary = QStringLiteral("seq=%1").arg(f.seq);
            m_quality->recordHeartbeat(f.deviceId, bytes);
            break;
        }
        case Protocol::MsgType::Event: {
            e.type = QStringLiteral("EVENT");
            const QString ev = o.value(QStringLiteral("event")).toString();
            const QString st = o.value(QStringLiteral("state")).toString();
            const QString lv = o.value(QStringLiteral("level")).toString(QStringLiteral("warning"));
            QString s = QStringLiteral("%1 %2 %3").arg(ev, st, lv);
            const QString msg = o.value(QStringLiteral("msg")).toString();
            if (!msg.isEmpty())
                s += QStringLiteral(" · %1").arg(msg);
            e.summary = s;
            if (st.compare(QLatin1String("active"), Qt::CaseInsensitive) == 0)
                e.level = lv.compare(QLatin1String("critical"), Qt::CaseInsensitive) == 0
                              ? LogLevel::Error
                              : LogLevel::Warn;
            m_quality->recordEvent(f.deviceId, bytes);
            break;
        }
        case Protocol::MsgType::Ack: {
            e.type = QStringLiteral("ACK");
            const QString status = o.value(QStringLiteral("status")).toString();
            const int code = static_cast<int>(o.value(QStringLiteral("code")).toDouble(0));
            QString s = QStringLiteral("cmd_id=%1 %2 code=%3")
                            .arg(o.value(QStringLiteral("cmd_id")).toString(), status)
                            .arg(code);
            const QString msg = o.value(QStringLiteral("msg")).toString();
            if (!msg.isEmpty())
                s += QStringLiteral(" · %1").arg(msg);
            e.summary = s;
            e.level = status == QLatin1String("ok") ? LogLevel::Ok : LogLevel::Warn;
            m_quality->recordAck(f.deviceId, bytes);
            break;
        }
        case Protocol::MsgType::Cmd: {
            // 设备侧不应上送 cmd：帧本身能解析，但随后 DeviceServer 会报 badFrame（见 [bad] 条目）
            e.type = QStringLiteral("CMD");
            e.level = LogLevel::Warn;
            e.summary = QStringLiteral("cmd_id=%1 name=%2")
                            .arg(o.value(QStringLiteral("cmd_id")).toString(),
                                 o.value(QStringLiteral("name")).toString());
            break;
        }
        default:
            e.type = QStringLiteral("RAW");
            e.summary = e.raw.left(160);
            break;
        }
    } else {
        // 解析失败的帧不在这里计“异常”：随后的 badFrame 信号统一计入 m_badFrames 与 m_quality
        e.type = QStringLiteral("RAW");
        e.level = LogLevel::Warn;
        e.summary = QStringLiteral("未通过协议解析：%1").arg(r.error);
    }

    logEntry(e);
    refreshStatus();
}

void MainWindow::onBadFrame(const QString &peer, const QString &reason)
{
    ++m_badFrames;
    const QString dev = m_peerDevice.value(peer); // hello 之后才知道对端属于哪台设备
    m_quality->recordBadFrame(dev);
    logEntry(sysEntry(LogLevel::Error, dev, QStringLiteral("BAD"),
                      QStringLiteral("[bad] %1 | %2").arg(peer, reason)));
    refreshStatus();
}

void MainWindow::onDeviceOnline(const DeviceState &state)
{
    const bool firstRow = (m_model->rowCount() == 0);
    m_model->applyState(state);
    m_panel->setDeviceOnline(state.deviceId, true);
    m_control->upsertDevice(state);
    m_commands->setDeviceOnline(state.deviceId, true);
    m_alarmManager->setDeviceOnline(state.deviceId, true);
    m_peerDevice.insert(state.peer, state.deviceId);
    m_quality->setOnline(state.deviceId, true);

    // 第一台设备上线后自动选中，监控面板随之显示这台设备
    if (firstRow && m_table->selectionModel() && !m_table->selectionModel()->hasSelection()) {
        if (m_proxy->rowCount() > 0)
            m_table->selectRow(0);
    }

    logEntry(sysEntry(LogLevel::Ok, state.deviceId, QStringLiteral("ONLINE"),
                      QStringLiteral("[online] %1  peer=%2  fw=%3  sensors=[%4]")
                          .arg(state.deviceId, state.peer, state.fw,
                               state.sensors.join(QLatin1Char(',')))));
}

void MainWindow::onDeviceOffline(const QString &deviceId, const QString &reason)
{
    m_model->setOffline(deviceId, reason);
    m_panel->setDeviceOnline(deviceId, false, reason);
    m_quality->setOnline(deviceId, false, reason);
    logEntry(sysEntry(LogLevel::Warn, deviceId, QStringLiteral("OFFLINE"),
                      QStringLiteral("[offline] %1  原因：%2").arg(deviceId, reason)));
    // 同步到控制页与命令管理器（在线状态变化 + 等待中的命令立即判失败）
    m_control->setDeviceOffline(deviceId, reason);
    m_commands->setDeviceOnline(deviceId, false);
    m_alarmManager->setDeviceOnline(deviceId, false, reason);
}

void MainWindow::onDeviceUpdated(const DeviceState &state)
{
    // 仅刷新表格里的"最后活跃/最近序号"等列，不再写日志（心跳很频繁）
    m_model->applyState(state);
    m_control->upsertDevice(state); // 控制页只更新设备提示（对端/固件/最近状态）
}

void MainWindow::onTelemetry(const TelemetryRecord &rec)
{
    // 先进内存历史缓冲（供曲线/卡片 200 ms 轮询），再交给存储层合批入库，最后写日志
    m_store->addRecord(rec);
    m_storage->appendRecord(rec);
    // [data] 只写入实时监控页下方的文本日志；通信日志页已在 onRawLine 以 TELEMETRY 帧记录（含原始 payload），不再重复建条
    logLine(QStringLiteral("[data] %1  seq=%2  %3")
                .arg(rec.deviceId).arg(rec.seq).arg(formatPayload(rec.payload)));
    // 本地规则评估（阈值 + 迟滞）：触发/恢复会再写 [alarm] 日志
    m_alarmManager->evaluateTelemetry(rec);
}

void MainWindow::onSeqAnomaly(const QString &deviceId, const QString &kind, const QString &detail)
{
    logEntry(sysEntry(LogLevel::Warn, deviceId, QStringLiteral("SEQ"),
                      QStringLiteral("[warn] 序号%1 %2：%3").arg(kind, deviceId, detail)));
}

void MainWindow::onUnknownDevice(const QString &deviceId)
{
    logEntry(sysEntry(LogLevel::Warn, deviceId, QStringLiteral("DROP"),
                      QStringLiteral("[drop] 收到未注册设备 %1 的报文").arg(deviceId)));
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
    logEntry(sysEntry(LogLevel::Info, QString(), QStringLiteral("NOTE"),
                      QStringLiteral("[note] %1").arg(text)));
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
    m_control->selectDevice(st.deviceId); // 设备控制页的目标设备跟随设备表选中行
}

void MainWindow::onStorageOpened(bool ok, const QString &dbPath, const QString &error,
                                 qint64 totalRows, const QStringList &devices)
{
    const QString count = QLocale(QLocale::Chinese).toString(static_cast<qlonglong>(totalRows));
    if (ok) {
        // 标题栏 + 状态栏都给出 "SQLite OK"，验收时一眼能确认落库链路已就绪
        setWindowTitle(QStringLiteral("ESP32 多传感器监控终端 — Monitor · SQLite OK"));
        m_dbLabel->setText(QStringLiteral("SQLite OK · %1 条").arg(count));
        m_dbLabel->setStyleSheet(QStringLiteral(
            "color: #166534; background: #dcfce7; border: 1px solid #86efac;"
            " border-radius: 4px; padding: 2px 8px;"));
        logEntry(sysEntry(LogLevel::Ok, QString(), QStringLiteral("DB"),
                          QStringLiteral("[db] 数据库就绪：%1（已有 %2 条，%3 台设备）")
                              .arg(QDir::toNativeSeparators(dbPath)).arg(totalRows).arg(devices.size())));

        m_history->setDbInfo(dbPath, totalRows);
        m_history->setDevices(devices);
        m_history->setDbReady(true);
        m_history->refreshNow(); // 预加载一页，切过去即可看到历史数据
        m_storage->requestAlarms(AlarmManager::kDefaultLoadLimit); // 载入告警历史（步骤8）
    } else {
        setWindowTitle(QStringLiteral("ESP32 多传感器监控终端 — Monitor · SQLite 失败"));
        m_dbLabel->setText(QStringLiteral("SQLite 失败"));
        m_dbLabel->setStyleSheet(QStringLiteral(
            "color: #b91c1c; background: #fee2e2; border: 1px solid #fca5a5;"
            " border-radius: 4px; padding: 2px 8px;"));
        logEntry(sysEntry(LogLevel::Error, QString(), QStringLiteral("DB"),
                          QStringLiteral("[db] 打开失败：%1").arg(error)));
        m_history->setDbInfo(dbPath, 0);
        m_history->setDbReady(false, error);
    }
}

void MainWindow::onStorageTotal(qint64 totalRows)
{
    m_dbLabel->setText(QStringLiteral("SQLite OK · %1 条")
                           .arg(QLocale(QLocale::Chinese).toString(static_cast<qlonglong>(totalRows))));
    m_history->setDbInfo(m_storage->dbPath(), totalRows);
}

void MainWindow::onStorageError(const QString &message)
{
    logEntry(sysEntry(LogLevel::Error, QString(), QStringLiteral("DB"),
                      QStringLiteral("[db] %1").arg(message)));
}

void MainWindow::onExportFinished(bool ok, const QString &path, const QString &detail)
{
    if (ok) {
        logEntry(sysEntry(LogLevel::Ok, QString(), QStringLiteral("EXPORT"),
                          QStringLiteral("[export] 已导出 CSV → %1").arg(QDir::toNativeSeparators(path))));
    } else {
        logEntry(sysEntry(LogLevel::Error, QString(), QStringLiteral("EXPORT"),
                          QStringLiteral("[export] 导出失败：%1（%2）")
                              .arg(detail, QDir::toNativeSeparators(path))));
    }
}

void MainWindow::onRawTxLine(const QString &peer, const QByteArray &line)
{
    const int bytes = line.size() + 1;
    const QString raw = QString::fromUtf8(line);
    const Protocol::ParseResult r = Protocol::parseLine(line);

    LogEntry e;
    e.direction = LogDirection::Tx;
    e.level = LogLevel::Info;
    e.peer = peer;
    e.raw = raw;
    e.bytes = bytes;
    e.type = QStringLiteral("CMD");
    if (r.ok && r.frame.type == Protocol::MsgType::Cmd) {
        const Protocol::Frame &f = r.frame;
        const QString name = f.root.value(QStringLiteral("name")).toString();
        const QJsonObject params = f.root.value(QStringLiteral("params")).toObject();
        e.deviceId = f.deviceId;
        e.summary = QStringLiteral("→ %1 %2(%3) cmd_id=%4")
                        .arg(f.deviceId, name, CommandManager::formatParams(name, params),
                             f.root.value(QStringLiteral("cmd_id")).toString());
        m_quality->recordCommandTx(f.deviceId, bytes);
    } else {
        e.level = LogLevel::Warn;
        e.summary = raw.left(160);
    }
    logEntry(e);
}

void MainWindow::onCommandQueued(const CommandRecord &rec)
{
    QString text = QStringLiteral("[cmd] → %1 %2(%3) cmd_id=%4")
                       .arg(rec.deviceId, rec.name,
                            CommandManager::formatParams(rec.name, rec.params), rec.cmdId);
    if (rec.attempt > 1)
        text += QStringLiteral("（第 %1 次尝试）").arg(rec.attempt);
    logEntry(sysEntry(LogLevel::Info, rec.deviceId, QStringLiteral("CMD"), text));
}

void MainWindow::onCommandFinished(const CommandRecord &rec)
{
    const qint64 elapsed = rec.finishedMs > rec.sentMs ? rec.finishedMs - rec.sentMs : 0;
    const QString params = CommandManager::formatParams(rec.name, rec.params);
    switch (rec.status) {
    case CommandStatus::Ok: {
        QString text = QStringLiteral("[cmd] ack ✓ cmd_id=%1 %2 %3(%4) 成功 %5 ms")
                           .arg(rec.cmdId, rec.deviceId, rec.name, params)
                           .arg(elapsed);
        if (!rec.message.isEmpty())
            text += QStringLiteral(" · %1").arg(rec.message);
        logEntry(sysEntry(LogLevel::Ok, rec.deviceId, QStringLiteral("CMD"), text));
        m_quality->recordRtt(rec.deviceId, static_cast<int>(elapsed)); // 命令往返时延
        break;
    }
    case CommandStatus::Error: {
        QString text = QStringLiteral("[cmd] ack ✗ cmd_id=%1 %2 %3(%4) 失败 code=%5 %6 ms")
                           .arg(rec.cmdId, rec.deviceId, rec.name, params)
                           .arg(rec.code)
                           .arg(elapsed);
        if (!rec.message.isEmpty())
            text += QStringLiteral(" · %1").arg(rec.message);
        logEntry(sysEntry(LogLevel::Error, rec.deviceId, QStringLiteral("CMD"), text));
        m_quality->recordRtt(rec.deviceId, static_cast<int>(elapsed)); // 收到 ack 即有时延（失败也算）
        break;
    }
    case CommandStatus::Timeout:
        logEntry(sysEntry(LogLevel::Error, rec.deviceId, QStringLiteral("CMD"),
                          QStringLiteral("[cmd] 超时指令 cmd_id=%1 %2 %3(%4)：%5")
                              .arg(rec.cmdId, rec.deviceId, rec.name, params, rec.message)));
        break;
    case CommandStatus::Failed:
        logEntry(sysEntry(LogLevel::Error, rec.deviceId, QStringLiteral("CMD"),
                          QStringLiteral("[cmd] 未送达 cmd_id=%1 %2 %3(%4)：%5")
                              .arg(rec.cmdId, rec.deviceId, rec.name, params, rec.message)));
        break;
    case CommandStatus::Pending:
        break;
    }

    // set_threshold 收到 ack ok：把新阈值同步到本地规则（下一步遥测即按新阈值 + 迟滞判定）
    if (rec.status == CommandStatus::Ok && rec.name == QLatin1String("set_threshold")) {
        const QJsonValue tv = rec.params.value(QStringLiteral("temp_high"));
        const QJsonValue hv = rec.params.value(QStringLiteral("humi_high"));
        const QJsonValue cv = rec.params.value(QStringLiteral("co2_high"));
        if (tv.isDouble() && hv.isDouble() && cv.isDouble()) {
            m_alarmManager->applyThresholds(rec.deviceId, tv.toDouble(), hv.toDouble(),
                                            cv.toDouble());
        }
    }
}

void MainWindow::onLateAck(const QString &cmdId, const QString &deviceId, bool ok, int code,
                           const QString &msg)
{
    logEntry(sysEntry(LogLevel::Warn, deviceId, QStringLiteral("CMD"),
                      QStringLiteral("[cmd] 忽略 ack（未匹配或已过期）：cmd_id=%1 来自 %2 status=%3 code=%4 msg=%5")
                          .arg(cmdId, deviceId, ok ? QStringLiteral("ok") : QStringLiteral("error"))
                          .arg(code)
                          .arg(msg)));
}

void MainWindow::onDeviceEvent(const DeviceEvent &ev)
{
    QString text = QStringLiteral("[event] %1 %2 state=%3 level=%4")
                       .arg(ev.deviceId, ev.event, ev.state, ev.level);
    if (!ev.metric.isEmpty())
        text += QStringLiteral(" metric=%1").arg(ev.metric);
    if (ev.hasValue)
        text += QStringLiteral(" value=%1").arg(AlarmManager::formatValue(ev.metric, ev.value, true));
    if (ev.hasThreshold)
        text += QStringLiteral(" threshold=%1")
                    .arg(AlarmManager::formatValue(ev.metric, ev.threshold, true));
    if (!ev.message.isEmpty())
        text += QStringLiteral(" · %1").arg(ev.message);
    const bool active = ev.state.compare(QLatin1String("active"), Qt::CaseInsensitive) == 0;
    const bool critical = ev.level.compare(QLatin1String("critical"), Qt::CaseInsensitive) == 0;
    const LogLevel level = active ? (critical ? LogLevel::Error : LogLevel::Warn) : LogLevel::Ok;
    logEntry(sysEntry(level, ev.deviceId, QStringLiteral("EVENT"), text));
    m_alarmManager->ingestDeviceEvent(ev);
}

void MainWindow::onAlarmTriggered(const AlarmRecord &rec)
{
    QString text = QStringLiteral("[alarm] 触发 %1 %2 %3 · %4 · 来源 %5")
                       .arg(rec.alarmId, rec.deviceId, rec.title,
                            AlarmManager::severityText(rec.severity),
                            AlarmManager::sourceText(rec.source));
    if (rec.hasValue && rec.hasThreshold) {
        text += QStringLiteral(" · 当前 %1 > 阈值 %2")
                    .arg(AlarmManager::formatValue(rec.metric, rec.value, true),
                         AlarmManager::formatValue(rec.metric, rec.threshold, true));
    } else if (rec.hasValue) {
        text += QStringLiteral(" · 当前 %1")
                    .arg(AlarmManager::formatValue(rec.metric, rec.value, true));
    }
    if (!rec.message.isEmpty())
        text += QStringLiteral(" · %1").arg(rec.message);
    logEntry(sysEntry(rec.severity == AlarmSeverity::Critical ? LogLevel::Error : LogLevel::Warn,
                      rec.deviceId, QStringLiteral("ALARM"), text));
}

void MainWindow::onAlarmAcknowledged(const AlarmRecord &rec)
{
    logEntry(sysEntry(LogLevel::Info, rec.deviceId, QStringLiteral("ALARM"),
                      QStringLiteral("[alarm] 确认 %1 %2 %3（操作员已确认；活动告警继续跟踪，数值回落/设备 cleared 才恢复）")
                          .arg(rec.alarmId, rec.deviceId, rec.title)));
}

void MainWindow::onAlarmRecovered(const AlarmRecord &rec)
{
    const qint64 duration = rec.endedMs > rec.startedMs ? rec.endedMs - rec.startedMs : 0;
    QString text = QStringLiteral("[alarm] 恢复 %1 %2 %3 · 峰值 %4 · 持续 %5")
                       .arg(rec.alarmId, rec.deviceId, rec.title,
                            rec.hasValue ? AlarmManager::valueWithUnit(rec.metric, rec.peak)
                                         : QStringLiteral("—"),
                            AlarmManager::formatDuration(duration));
    if (!rec.message.isEmpty())
        text += QStringLiteral(" · %1").arg(rec.message);
    logEntry(sysEntry(LogLevel::Ok, rec.deviceId, QStringLiteral("ALARM"), text));
}

void MainWindow::onAlarmCountsChanged(int active, int unacked, int cleared)
{
    if (unacked > 0) {
        m_alarmLabel->setText(QStringLiteral("告警 未确认 %1 · 活动 %2").arg(unacked).arg(active));
        m_alarmLabel->setStyleSheet(QStringLiteral(
            "color: #b91c1c; background: #fee2e2; border: 1px solid #fca5a5;"
            " border-radius: 4px; padding: 2px 8px; font-weight: 600;"));
    } else if (active > 0) {
        m_alarmLabel->setText(QStringLiteral("告警 活动 %1（均已确认）").arg(active));
        m_alarmLabel->setStyleSheet(QStringLiteral(
            "color: #b45309; background: #fef3c7; border: 1px solid #fcd34d;"
            " border-radius: 4px; padding: 2px 8px;"));
    } else {
        m_alarmLabel->setText(cleared > 0 ? QStringLiteral("告警 无活动 · 已恢复 %1").arg(cleared)
                                          : QStringLiteral("告警 无活动"));
        m_alarmLabel->setStyleSheet(QStringLiteral(
            "color: #4b5563; background: #f3f4f6; border: 1px solid #d1d5db;"
            " border-radius: 4px; padding: 2px 8px;"));
    }
    if (m_alarmTab >= 0 && m_tabs) {
        m_tabs->setTabText(m_alarmTab, unacked > 0
                                            ? QStringLiteral("告警中心 (%1)").arg(unacked)
                                            : QStringLiteral("告警中心"));
    }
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
