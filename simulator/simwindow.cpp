#include "simwindow.h"
#include "nodesim.h"

#include <QCheckBox>
#include <QColor>
#include <QFontDatabase>
#include <QGridLayout>
#include <QGroupBox>
#include <QSignalBlocker>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QTableWidget>
#include <QTime>
#include <QTimer>
#include <QVBoxLayout>
#include <QWidget>

namespace {

enum Col {
    ColDeviceId = 0,
    ColLink,
    ColPeriod,
    ColTemp,
    ColHumi,
    ColLight,
    ColCo2,
    ColSent,
    ColAck,
    ColLastEvent,
    ColCount
};

// 三个默认人设 + 其余节点的通用人设
NodeSim::Profile makeProfile(int index)
{
    NodeSim::Profile p;
    p.deviceId = QStringLiteral("sim-%1").arg(index + 1, 2, 10, QLatin1Char('0'));
    p.fw = QStringLiteral("1.0");

    if (index == 0) {            // sim-01：正常设备
        p.tempBase = 24.0;
        p.tempAmp = 2.0;
        p.humiBase = 55.0;
    } else if (index == 1) {     // sim-02：温度偏高，偶尔冲过 38 ℃，用于演示阈值告警
        p.tempBase = 33.5;
        p.tempAmp = 4.0;
        p.humiBase = 45.0;
        p.fw = QStringLiteral("1.1");
    } else if (index == 2) {     // sim-03：每 60 s 主动断线一次，用于演示离线判定与重连
        p.tempBase = 21.0;
        p.tempAmp = 1.5;
        p.humiBase = 60.0;
        p.dropEverySec = 60;
        p.fw = QStringLiteral("1.2");
    } else {
        p.tempBase = 22.0 + (index % 3) * 2.0;
        p.tempAmp = 1.5;
        p.humiBase = 52.0 + (index % 4) * 4.0;
        p.fw = QStringLiteral("1.0");
    }
    return p;
}

QTableWidgetItem *makeItem(const QString &text, Qt::Alignment align = Qt::AlignCenter)
{
    QTableWidgetItem *it = new QTableWidgetItem(text);
    it->setTextAlignment(int(align));
    it->setFlags(it->flags() & ~Qt::ItemIsEditable);
    return it;
}

} // namespace

SimWindow::SimWindow(const QString &host, quint16 port, int nodes, int periodMs,
                     bool autoStart, QWidget *parent)
    : QMainWindow(parent)
{
    setWindowTitle(QStringLiteral("ESP32 设备模拟器 — Simulator"));
    resize(1020, 660);
    buildUi();

    if (!host.isEmpty())
        m_host->setText(host);
    if (port > 0)
        m_port->setValue(port);
    if (nodes > 0)
        m_count->setValue(qBound(1, nodes, 8));
    if (periodMs > 0) {
        // 先屏蔽信号：此时还没有节点，等 rebuildNodes 时统一 setPeriodMs
        QSignalBlocker blocker(m_period);
        m_period->setValue(qBound(100, periodMs, 10000));
    }

    rebuildNodes(m_count->value());

    if (autoStart)
        QTimer::singleShot(0, this, &SimWindow::onStart);
}

void SimWindow::buildUi()
{
    QWidget *central = new QWidget(this);
    QVBoxLayout *root = new QVBoxLayout(central);
    root->setContentsMargins(12, 10, 12, 10);
    root->setSpacing(8);

    // ---- 连接参数 ----
    QGroupBox *connBox = new QGroupBox(QStringLiteral("连接参数（模拟器作为客户端主动连入监控端）"), central);
    QHBoxLayout *connRow = new QHBoxLayout(connBox);
    connRow->setContentsMargins(10, 8, 10, 8);
    connRow->setSpacing(8);

    m_host = new QLineEdit(QStringLiteral("127.0.0.1"), connBox);
    m_host->setFixedWidth(120);
    m_port = new QSpinBox(connBox);
    m_port->setRange(1, 65535);
    m_port->setValue(9000);
    m_port->setFixedWidth(80);
    m_count = new QSpinBox(connBox);
    m_count->setRange(1, 8);
    m_count->setValue(3);
    m_count->setFixedWidth(60);
    m_period = new QSpinBox(connBox);
    m_period->setRange(100, 10000);
    m_period->setSingleStep(100);
    m_period->setValue(1000);
    m_period->setSuffix(QStringLiteral(" ms"));
    m_period->setFixedWidth(100);
    m_autoReconnect = new QCheckBox(QStringLiteral("断线自动重连（3 s）"), connBox);
    m_autoReconnect->setChecked(true);

    m_btnStart = new QPushButton(QStringLiteral("启动模拟"), connBox);
    m_btnStart->setDefault(true);
    m_btnStop = new QPushButton(QStringLiteral("全部停止"), connBox);
    m_btnStop->setEnabled(false);

    connRow->addWidget(new QLabel(QStringLiteral("主机"), connBox));
    connRow->addWidget(m_host);
    connRow->addWidget(new QLabel(QStringLiteral("端口"), connBox));
    connRow->addWidget(m_port);
    connRow->addSpacing(6);
    connRow->addWidget(new QLabel(QStringLiteral("节点数"), connBox));
    connRow->addWidget(m_count);
    connRow->addWidget(new QLabel(QStringLiteral("上报周期"), connBox));
    connRow->addWidget(m_period);
    connRow->addWidget(m_autoReconnect);
    connRow->addStretch(1);
    connRow->addWidget(m_btnStart);
    connRow->addWidget(m_btnStop);
    root->addWidget(connBox);

    // ---- 节点表 ----
    m_table = new QTableWidget(0, ColCount, central);
    m_table->setHorizontalHeaderLabels({QStringLiteral("设备 ID"), QStringLiteral("连接状态"),
                                        QStringLiteral("周期"), QStringLiteral("温度 ℃"),
                                        QStringLiteral("湿度 %"), QStringLiteral("光照 lx"),
                                        QStringLiteral("CO₂ ppm"), QStringLiteral("已发遥测"),
                                        QStringLiteral("收到 ACK"), QStringLiteral("最近事件")});
    m_table->verticalHeader()->setVisible(false);
    m_table->verticalHeader()->setDefaultSectionSize(30);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setSelectionMode(QAbstractItemView::SingleSelection);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->setAlternatingRowColors(true);
    m_table->setShowGrid(false);
    m_table->horizontalHeader()->setStretchLastSection(true);
    m_table->setColumnWidth(ColDeviceId, 90);
    m_table->setColumnWidth(ColLink, 90);
    m_table->setColumnWidth(ColPeriod, 70);
    m_table->setColumnWidth(ColTemp, 78);
    m_table->setColumnWidth(ColHumi, 72);
    m_table->setColumnWidth(ColLight, 78);
    m_table->setColumnWidth(ColCo2, 82);
    m_table->setColumnWidth(ColSent, 78);
    m_table->setColumnWidth(ColAck, 78);
    root->addWidget(m_table, 3);

    // ---- 故障注入 ----
    QGroupBox *faultBox = new QGroupBox(QStringLiteral("故障注入（作用于表格中选中的节点）"), central);
    QHBoxLayout *faultRow = new QHBoxLayout;
    faultRow->setContentsMargins(0, 0, 0, 0);
    faultRow->setSpacing(8);

    m_btnBadJson = new QPushButton(QStringLiteral("非法 JSON"), faultBox);
    m_btnHalfPacket = new QPushButton(QStringLiteral("半包拆发"), faultBox);
    m_btnDupSeq = new QPushButton(QStringLiteral("重复 seq"), faultBox);
    m_btnDrop = new QPushButton(QStringLiteral("立即断线"), faultBox);
    m_btnPauseTel = new QPushButton(QStringLiteral("暂停遥测"), faultBox);
    m_btnPauseTel->setCheckable(true);
    m_btnPauseHb = new QPushButton(QStringLiteral("暂停心跳"), faultBox);
    m_btnPauseHb->setCheckable(true);
    m_btnIgnoreAck = new QPushButton(QStringLiteral("忽略下次 cmd"), faultBox);
    m_btnIgnoreAck->setToolTip(QStringLiteral("收到下一条 cmd 时不执行也不回 ack，用于验证监控端 3 s 超时与重试"));
    m_btnSensorFault = new QPushButton(QStringLiteral("传感器故障"), faultBox);
    m_btnSensorFault->setCheckable(true);
    m_btnSensorFault->setToolTip(
        QStringLiteral("立即上报 event sensor_fault active（严重）/ cleared，用于验证设备事件通道告警"));

    faultRow->addWidget(m_btnBadJson);
    faultRow->addWidget(m_btnHalfPacket);
    faultRow->addWidget(m_btnDupSeq);
    faultRow->addWidget(m_btnDrop);
    faultRow->addSpacing(12);
    faultRow->addWidget(m_btnPauseTel);
    faultRow->addWidget(m_btnPauseHb);
    faultRow->addWidget(m_btnIgnoreAck);
    faultRow->addWidget(m_btnSensorFault);
    faultRow->addStretch(1);

    QLabel *tip = new QLabel(
        QStringLiteral("除“传感器故障”立即上报 event 外，其余注入只作用于下一次上报；忽略 cmd 会让监控端 3 s 后判超时"),
        faultBox);
    tip->setStyleSheet(QStringLiteral("color: #6b7280;"));
    QVBoxLayout *faultLayout = new QVBoxLayout(faultBox);
    faultLayout->setContentsMargins(10, 8, 10, 6);
    faultLayout->setSpacing(4);
    faultLayout->addLayout(faultRow);
    faultLayout->addWidget(tip);
    root->addWidget(faultBox);

    // ---- 日志 ----
    m_log = new QPlainTextEdit(central);
    m_log->setReadOnly(true);
    m_log->setMaximumBlockCount(2000);
    m_log->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    m_log->setPlaceholderText(QStringLiteral("这里显示连接状态、命令应答与故障注入记录…"));
    root->addWidget(m_log, 2);

    setCentralWidget(central);

    // ---- 信号连接 ----
    connect(m_btnStart, &QPushButton::clicked, this, &SimWindow::onStart);
    connect(m_btnStop, &QPushButton::clicked, this, &SimWindow::onStopAll);
    connect(m_period, QOverload<int>::of(&QSpinBox::valueChanged), this, &SimWindow::onPeriodChanged);
    connect(m_autoReconnect, &QCheckBox::toggled, this, &SimWindow::onAutoReconnectToggled);
    connect(m_table, &QTableWidget::itemSelectionChanged, this, &SimWindow::onSelectionChanged);

    connect(m_btnBadJson, &QPushButton::clicked, this, &SimWindow::onInjectBadJson);
    connect(m_btnHalfPacket, &QPushButton::clicked, this, &SimWindow::onInjectHalfPacket);
    connect(m_btnDupSeq, &QPushButton::clicked, this, &SimWindow::onInjectDupSeq);
    connect(m_btnDrop, &QPushButton::clicked, this, &SimWindow::onInjectDrop);
    connect(m_btnPauseTel, &QPushButton::toggled, this, &SimWindow::onTogglePauseTelemetry);
    connect(m_btnPauseHb, &QPushButton::toggled, this, &SimWindow::onTogglePauseHeartbeat);
    connect(m_btnIgnoreAck, &QPushButton::clicked, this, &SimWindow::onInjectIgnoreAck);
    connect(m_btnSensorFault, &QPushButton::toggled, this, &SimWindow::onToggleSensorFault);

    updateButtons();
}

void SimWindow::rebuildNodes(int count)
{
    // 运行中不允许重建（启动时相关控件已禁用，这里再兜一层）
    if (m_running)
        return;
    qDeleteAll(m_nodes);
    m_nodes.clear();

    m_table->setRowCount(count);
    for (int i = 0; i < count; ++i) {
        NodeSim *node = new NodeSim(makeProfile(i), this);
        node->setPeriodMs(m_period->value());
        node->setAutoReconnect(m_autoReconnect->isChecked());
        connect(node, &NodeSim::updated, this, &SimWindow::onNodeUpdated);
        connect(node, &NodeSim::log, this, &SimWindow::onLog);
        m_nodes.append(node);
        refreshRow(i);
    }
    if (count > 0)
        m_table->selectRow(0);
    updateButtons();
}

NodeSim *SimWindow::selectedNode() const
{
    const int row = m_table->currentRow();
    if (row < 0 || row >= m_nodes.size())
        return nullptr;
    return m_nodes.at(row);
}

void SimWindow::refreshRow(int row)
{
    if (row < 0 || row >= m_nodes.size())
        return;
    const NodeSim *n = m_nodes.at(row);

    auto setText = [this, row](int col, const QString &text) {
        QTableWidgetItem *it = m_table->item(row, col);
        if (!it) {
            it = makeItem(text);
            m_table->setItem(row, col, it);
        } else if (it->text() != text) {
            it->setText(text);
        }
        return it;
    };

    setText(ColDeviceId, n->deviceId());

    QTableWidgetItem *link = setText(ColLink, n->linkStateText());
    switch (n->linkState()) {
    case NodeSim::LinkState::Connected:
        link->setForeground(QColor(0x15, 0x80, 0x3d));
        break;
    case NodeSim::LinkState::Connecting:
    case NodeSim::LinkState::WaitingRetry:
        link->setForeground(QColor(0xb4, 0x53, 0x09));
        break;
    default:
        link->setForeground(QColor(0x6b, 0x72, 0x80));
        break;
    }

    setText(ColPeriod, QString::number(n->periodMs()));
    setText(ColTemp, QString::number(n->temp(), 'f', 1));
    setText(ColHumi, QString::number(n->humi(), 'f', 1));
    setText(ColLight, QString::number(n->light(), 'f', 0));
    setText(ColCo2, QString::number(n->co2(), 'f', 0));
    setText(ColSent, QString::number(n->telemetrySent()));
    setText(ColAck, QString::number(n->acksReceived()));

    QTableWidgetItem *ev = setText(ColLastEvent, n->lastEvent());
    ev->setTextAlignment(int(Qt::AlignVCenter | Qt::AlignLeft));
    ev->setToolTip(n->lastEvent());
}

void SimWindow::onNodeUpdated()
{
    NodeSim *node = qobject_cast<NodeSim *>(sender());
    if (!node)
        return;
    const int row = m_nodes.indexOf(node);
    if (row >= 0)
        refreshRow(row);
}

void SimWindow::onLog(const QString &text)
{
    m_log->appendPlainText(QStringLiteral("%1  %2")
                               .arg(QTime::currentTime().toString(QStringLiteral("HH:mm:ss")), text));
}

void SimWindow::onStart()
{
    if (m_running)
        return;
    if (m_nodes.isEmpty())
        rebuildNodes(m_count->value());

    const QString host = m_host->text().trimmed().isEmpty() ? QStringLiteral("127.0.0.1")
                                                            : m_host->text().trimmed();
    const quint16 port = static_cast<quint16>(m_port->value());

    m_running = true;
    for (NodeSim *n : m_nodes) {
        n->setPeriodMs(m_period->value());
        n->setAutoReconnect(m_autoReconnect->isChecked());
        n->start(host, port);
    }

    m_host->setEnabled(false);
    m_port->setEnabled(false);
    m_count->setEnabled(false);
    m_btnStart->setEnabled(false);
    m_btnStop->setEnabled(true);
    onLog(QStringLiteral("启动 %1 个虚拟节点 → %2:%3，上报周期 %4 ms")
              .arg(m_nodes.size()).arg(host).arg(port).arg(m_period->value()));
    updateButtons();
}

void SimWindow::onStopAll()
{
    if (!m_running)
        return;
    m_running = false;
    for (NodeSim *n : m_nodes)
        n->stop();

    m_host->setEnabled(true);
    m_port->setEnabled(true);
    m_count->setEnabled(true);
    m_btnStart->setEnabled(true);
    m_btnStop->setEnabled(false);
    onLog(QStringLiteral("已停止全部节点"));
    updateButtons();
}

void SimWindow::onSelectionChanged()
{
    NodeSim *node = selectedNode();
    if (node) {
        QSignalBlocker b1(m_btnPauseTel);
        QSignalBlocker b2(m_btnPauseHb);
        QSignalBlocker b3(m_btnSensorFault);
        m_btnPauseTel->setChecked(node->telemetryPaused());
        m_btnPauseHb->setChecked(node->heartbeatPaused());
        m_btnSensorFault->setChecked(node->sensorFault());
        m_btnPauseTel->setText(node->telemetryPaused() ? QStringLiteral("恢复遥测")
                                                       : QStringLiteral("暂停遥测"));
        m_btnPauseHb->setText(node->heartbeatPaused() ? QStringLiteral("恢复心跳")
                                                      : QStringLiteral("暂停心跳"));
        m_btnSensorFault->setText(node->sensorFault() ? QStringLiteral("恢复传感器")
                                                      : QStringLiteral("传感器故障"));
    }
    updateButtons();
}

void SimWindow::onPeriodChanged(int ms)
{
    // 运行中改周期：直接作用于所有节点（等同监控端下发 set_sample_period 的效果）
    for (NodeSim *n : m_nodes)
        n->setPeriodMs(ms);
    if (m_running)
        onLog(QStringLiteral("上报周期改为 %1 ms（作用于全部节点）").arg(ms));
}

void SimWindow::onAutoReconnectToggled(bool on)
{
    for (NodeSim *n : m_nodes)
        n->setAutoReconnect(on);
}

void SimWindow::updateButtons()
{
    NodeSim *node = selectedNode();
    const bool hasNode = (node != nullptr);
    m_btnBadJson->setEnabled(hasNode);
    m_btnHalfPacket->setEnabled(hasNode);
    m_btnDupSeq->setEnabled(hasNode);
    m_btnDrop->setEnabled(hasNode);
    m_btnPauseTel->setEnabled(hasNode);
    m_btnPauseHb->setEnabled(hasNode);
    m_btnIgnoreAck->setEnabled(hasNode);
    m_btnSensorFault->setEnabled(hasNode);
}

void SimWindow::onInjectBadJson()
{
    if (NodeSim *n = selectedNode())
        n->injectBadJson();
}

void SimWindow::onInjectHalfPacket()
{
    if (NodeSim *n = selectedNode())
        n->injectHalfPacket();
}

void SimWindow::onInjectDupSeq()
{
    if (NodeSim *n = selectedNode())
        n->duplicateSeqNext();
}

void SimWindow::onInjectDrop()
{
    if (NodeSim *n = selectedNode())
        n->dropNow();
}

void SimWindow::onInjectIgnoreAck()
{
    if (NodeSim *n = selectedNode())
        n->injectIgnoreAck();
}

void SimWindow::onToggleSensorFault(bool on)
{
    NodeSim *n = selectedNode();
    if (!n)
        return;
    n->setSensorFault(on);
    // 未连接时 NodeSim 会拒绝并保持原状态：把按钮勾选与文字拉回实际状态
    QSignalBlocker blocker(m_btnSensorFault);
    m_btnSensorFault->setChecked(n->sensorFault());
    m_btnSensorFault->setText(n->sensorFault() ? QStringLiteral("恢复传感器")
                                               : QStringLiteral("传感器故障"));
}

void SimWindow::onTogglePauseTelemetry(bool on)
{
    NodeSim *n = selectedNode();
    if (!n) {
        return;
    }
    n->setPauseTelemetry(on);
    m_btnPauseTel->setText(on ? QStringLiteral("恢复遥测") : QStringLiteral("暂停遥测"));
}

void SimWindow::onTogglePauseHeartbeat(bool on)
{
    NodeSim *n = selectedNode();
    if (!n) {
        return;
    }
    n->setPauseHeartbeat(on);
    m_btnPauseHb->setText(on ? QStringLiteral("恢复心跳") : QStringLiteral("暂停心跳"));
}
