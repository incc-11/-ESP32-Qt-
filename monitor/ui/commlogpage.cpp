#include "commlogpage.h"

#include "core/qualitystats.h"
#include "model/logtablemodel.h"
#include "model/qualitytablemodel.h"

#include <QComboBox>
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFontDatabase>
#include <QFrame>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QItemSelectionModel>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollBar>
#include <QShowEvent>
#include <QSignalBlocker>
#include <QSortFilterProxyModel>
#include <QSplitter>
#include <QTableView>
#include <QTimer>
#include <QVBoxLayout>

namespace {

const char kCardStyle[] =
    "QFrame#statCard { background: #f9fafb; border: 1px solid #e5e7eb; border-radius: 6px; }";
const char kDetailStyle[] =
    "QFrame#detailCard { background: #f9fafb; border: 1px solid #e5e7eb; border-radius: 6px; }";
const char kTitleStyle[] = "font-size: 14px; font-weight: 600;";

QString grouped(int value)
{
    return QLocale(QLocale::Chinese).toString(static_cast<qlonglong>(value));
}

// CSV 字段转义：含逗号/引号/换行时用双引号包起来，内部引号翻倍
QString csvEscape(const QString &s)
{
    if (!s.contains(QLatin1Char(',')) && !s.contains(QLatin1Char('"'))
        && !s.contains(QLatin1Char('\n')) && !s.contains(QLatin1Char('\r'))) {
        return s;
    }
    QString out = s;
    out.replace(QLatin1Char('"'), QStringLiteral("\"\""));
    return QLatin1Char('"') + out + QLatin1Char('"');
}

} // namespace

CommLogPage::CommLogPage(QualityStats *stats, QWidget *parent)
    : QWidget(parent)
    , m_stats(stats)
{
    buildUi();

    m_timer = new QTimer(this);
    m_timer->setInterval(1000);
    connect(m_timer, &QTimer::timeout, this, &CommLogPage::onTick);
    m_timer->start();

    // 注意：必须用 selectionChanged（行选中完成之后才发），currentRowChanged 在鼠标按下时先于
    // 行选择命令发出，此刻 hasSelection() 仍为 false，会导致详情区读不到选中行
    connect(m_logTable->selectionModel(), &QItemSelectionModel::selectionChanged, this,
            [this](const QItemSelection &, const QItemSelection &) { onSelectionChanged(); });

    refreshDeviceFilter();
    refreshQuality();
    refreshKpi();
    refreshCounters();
    clearDetail();
}

int CommLogPage::logCount() const
{
    return m_model ? m_model->count() : 0;
}

int CommLogPage::pendingCount() const
{
    return m_pending.size();
}

// ---------------- 构建界面 ----------------

void CommLogPage::buildUi()
{
    QVBoxLayout *root = new QVBoxLayout(this);
    root->setContentsMargins(10, 8, 10, 8);
    root->setSpacing(0);

    QSplitter *vsplit = new QSplitter(Qt::Vertical, this);
    vsplit->setChildrenCollapsible(false);

    // ---- 上部：标题 + KPI 卡片 + 设备质量表 ----
    QWidget *top = new QWidget(vsplit);
    QVBoxLayout *topLay = new QVBoxLayout(top);
    topLay->setContentsMargins(0, 0, 0, 0);
    topLay->setSpacing(6);

    QLabel *title = new QLabel(QStringLiteral("通信日志与通信质量"), top);
    title->setStyleSheet(QLatin1String(kTitleStyle));
    QLabel *hint = new QLabel(
        QStringLiteral("按帧与设备汇总收发质量（口径见卡片 / 质量表悬停提示）· 统计只保存在本次运行内存中"), top);
    hint->setObjectName(QStringLiteral("hintLabel"));
    m_logCountLabel = new QLabel(top);
    m_logCountLabel->setObjectName(QStringLiteral("hintLabel"));
    // 暂停提示放在标题行右侧（只在该行有富余空间，不会挤占日志工具栏的筛选/按钮）
    m_pendingLabel = new QLabel(top);
    m_pendingLabel->setStyleSheet(QStringLiteral("color: #b45309; font-weight: 600;"));
    m_pendingLabel->setVisible(false);

    QHBoxLayout *titleRow = new QHBoxLayout;
    titleRow->setContentsMargins(0, 0, 0, 0);
    titleRow->setSpacing(8);
    titleRow->addWidget(title);
    titleRow->addSpacing(4);
    titleRow->addWidget(hint);
    titleRow->addStretch(1);
    titleRow->addWidget(m_pendingLabel);
    titleRow->addWidget(m_logCountLabel);

    topLay->addLayout(titleRow);
    topLay->addWidget(buildKpiRow());
    topLay->addWidget(buildQualityPanel(), 1);

    // ---- 下部：报文日志（工具栏 + 表 + 详情） ----
    QWidget *bottom = new QWidget(vsplit);
    QVBoxLayout *botLay = new QVBoxLayout(bottom);
    botLay->setContentsMargins(0, 0, 0, 0);
    botLay->setSpacing(6);
    botLay->addWidget(buildLogPanel(), 1);

    vsplit->addWidget(top);
    vsplit->addWidget(bottom);
    vsplit->setStretchFactor(0, 2);
    vsplit->setStretchFactor(1, 3);
    vsplit->setSizes(QList<int>() << 300 << 470);

    root->addWidget(vsplit);
}

QWidget *CommLogPage::buildKpiRow()
{
    struct Def {
        const char *title;
        const char *tip;
    };
    const Def defs[] = {
        {"接收帧", "解析成功的接收帧（hello / telemetry / heartbeat / event / ack）数量；速率 = 最近 5 s 滑动窗口平均。"},
        {"发送帧", "监控端实际写入 socket 的 cmd 帧数量；累计字节为帧长（含结尾 \\n）。"},
        {"非法 · 异常帧", "传输层坏帧（帧超长 / 缓冲溢出）+ 协议校验失败（缺字段、非法值、方向错误等 badFrame）。"},
        {"序号完整率", "完整率 = 1 − 丢失 /（收到遥测 + 丢失）；丢失 = 同会话内 telemetry.seq 跳变时缺少的条数，重复 / 乱序只单列、不计入丢失。"},
        {"命令往返时延", "命令发出到收到 ack（成功或失败均计）的毫秒差；超时 / 未送达不计入。"},
        {"在线设备", "在线设备数 / 已登记设备数（产生过会话的设备）；会话 = hello 次数，掉线 = 离线事件次数（含心跳超时）。"},
    };

    QWidget *row = new QWidget(this);
    QHBoxLayout *lay = new QHBoxLayout(row);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(8);

    m_cards.clear();
    for (const Def &d : defs) {
        QFrame *card = new QFrame(row);
        card->setObjectName(QStringLiteral("statCard"));
        card->setStyleSheet(QLatin1String(kCardStyle));
        card->setToolTip(QString::fromUtf8(d.tip));
        card->setMinimumHeight(72);

        QLabel *t = new QLabel(QString::fromUtf8(d.title), card);
        t->setStyleSheet(QStringLiteral("font-size: 11px; color: #6b7280;"));
        QLabel *value = new QLabel(QStringLiteral("—"), card);
        value->setStyleSheet(QStringLiteral("font-size: 18px; font-weight: 700; color: #111827;"));
        QLabel *sub = new QLabel(QStringLiteral(" "), card);
        sub->setStyleSheet(QStringLiteral("font-size: 11px; color: #6b7280;"));

        QVBoxLayout *v = new QVBoxLayout(card);
        v->setContentsMargins(10, 6, 10, 6);
        v->setSpacing(1);
        v->addWidget(t);
        v->addWidget(value);
        v->addWidget(sub);

        lay->addWidget(card, 1);
        Card c;
        c.value = value;
        c.sub = sub;
        m_cards.append(c);
    }
    return row;
}

QWidget *CommLogPage::buildQualityPanel()
{
    QWidget *panel = new QWidget(this);
    QVBoxLayout *lay = new QVBoxLayout(panel);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(6);

    QLabel *title = new QLabel(QStringLiteral("设备通信质量"), panel);
    title->setStyleSheet(QStringLiteral("font-size: 13px; font-weight: 600;"));
    QLabel *hint = new QLabel(
        QStringLiteral("每个设备一行 · 点击表头排序 · 丢包率按遥测序号缺口计算 · 悬停行查看完整统计口径"), panel);
    hint->setObjectName(QStringLiteral("hintLabel"));

    m_qualityCountLabel = new QLabel(panel);
    m_qualityCountLabel->setObjectName(QStringLiteral("hintLabel"));

    m_resetBtn = new QPushButton(QStringLiteral("重置统计"), panel);
    m_resetBtn->setMinimumHeight(26);
    m_resetBtn->setToolTip(QStringLiteral("清零全部质量计数与速率窗口（已记录的日志保留）"));

    QHBoxLayout *headerRow = new QHBoxLayout;
    headerRow->setContentsMargins(0, 0, 0, 0);
    headerRow->setSpacing(8);
    headerRow->addWidget(title);
    headerRow->addSpacing(4);
    headerRow->addWidget(hint);
    headerRow->addStretch(1);
    headerRow->addWidget(m_qualityCountLabel);
    headerRow->addWidget(m_resetBtn);

    m_qualityModel = new QualityTableModel(this);
    m_qualityProxy = new QSortFilterProxyModel(this);
    m_qualityProxy->setSourceModel(m_qualityModel);
    m_qualityProxy->setSortRole(QualityTableModel::SortRole);
    m_qualityProxy->setDynamicSortFilter(true);

    m_qualityTable = new QTableView(panel);
    m_qualityTable->setModel(m_qualityProxy);
    m_qualityTable->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_qualityTable->setSelectionMode(QAbstractItemView::SingleSelection);
    m_qualityTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_qualityTable->setAlternatingRowColors(true);
    m_qualityTable->setShowGrid(false);
    m_qualityTable->setWordWrap(false);
    m_qualityTable->setSortingEnabled(true);
    m_qualityTable->verticalHeader()->setVisible(false);
    m_qualityTable->verticalHeader()->setDefaultSectionSize(27);
    m_qualityTable->horizontalHeader()->setHighlightSections(false);
    m_qualityTable->horizontalHeader()->setStretchLastSection(true);
    m_qualityTable->setColumnWidth(QualityTableModel::ColDevice, 104);
    m_qualityTable->setColumnWidth(QualityTableModel::ColStatus, 56);
    m_qualityTable->setColumnWidth(QualityTableModel::ColRx, 74);
    m_qualityTable->setColumnWidth(QualityTableModel::ColTx, 64);
    m_qualityTable->setColumnWidth(QualityTableModel::ColRxBytes, 82);
    m_qualityTable->setColumnWidth(QualityTableModel::ColLossRate, 74);
    m_qualityTable->setColumnWidth(QualityTableModel::ColLost, 54);
    m_qualityTable->setColumnWidth(QualityTableModel::ColDup, 54);
    m_qualityTable->setColumnWidth(QualityTableModel::ColOutOfOrder, 54);
    m_qualityTable->setColumnWidth(QualityTableModel::ColBad, 54);
    m_qualityTable->setColumnWidth(QualityTableModel::ColReconnect, 58);
    m_qualityTable->setColumnWidth(QualityTableModel::ColOffline, 58);
    m_qualityTable->setColumnWidth(QualityTableModel::ColRtt, 86);
    m_qualityTable->setColumnWidth(QualityTableModel::ColLastSeen, 94);
    m_qualityTable->sortByColumn(QualityTableModel::ColDevice, Qt::AscendingOrder);

    connect(m_resetBtn, &QPushButton::clicked, this, &CommLogPage::onResetStats);

    lay->addLayout(headerRow);
    lay->addWidget(m_qualityTable, 1);
    return panel;
}

QWidget *CommLogPage::buildLogPanel()
{
    QWidget *panel = new QWidget(this);
    QVBoxLayout *lay = new QVBoxLayout(panel);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(6);

    QLabel *title = new QLabel(QStringLiteral("报文日志"), panel);
    title->setStyleSheet(QLatin1String(kTitleStyle));
    QLabel *hint = new QLabel(
        QStringLiteral("按帧记录收发原始报文；连接 / 告警 / 命令 / 异常等系统条目同表呈现"), panel);
    hint->setObjectName(QStringLiteral("hintLabel"));

    auto makeFilter = [this](const QString &text) {
        QLabel *l = new QLabel(text, this);
        l->setObjectName(QStringLiteral("filterLabel"));
        return l;
    };

    m_dirCombo = new QComboBox(panel);
    m_dirCombo->addItem(QStringLiteral("全部方向"), -1);
    m_dirCombo->addItem(QStringLiteral("接收 RX"), static_cast<int>(LogDirection::Rx));
    m_dirCombo->addItem(QStringLiteral("发送 TX"), static_cast<int>(LogDirection::Tx));
    m_dirCombo->addItem(QStringLiteral("系统 SYS"), static_cast<int>(LogDirection::Sys));
    m_dirCombo->setMinimumHeight(28);
    m_dirCombo->setMinimumWidth(104);

    m_levelCombo = new QComboBox(panel);
    m_levelCombo->addItem(QStringLiteral("全部级别"), -1);
    m_levelCombo->addItem(QStringLiteral("错误"), static_cast<int>(LogLevel::Error));
    m_levelCombo->addItem(QStringLiteral("警告"), static_cast<int>(LogLevel::Warn));
    m_levelCombo->addItem(QStringLiteral("成功"), static_cast<int>(LogLevel::Ok));
    m_levelCombo->addItem(QStringLiteral("信息"), static_cast<int>(LogLevel::Info));
    m_levelCombo->setMinimumHeight(28);
    m_levelCombo->setMinimumWidth(100);

    m_deviceCombo = new QComboBox(panel);
    m_deviceCombo->addItem(QStringLiteral("全部设备"), QString());
    m_deviceCombo->setMinimumHeight(28);
    m_deviceCombo->setMinimumWidth(118);

    m_search = new QLineEdit(panel);
    m_search->setPlaceholderText(QStringLiteral("搜索摘要 / 类型 / 原始报文"));
    m_search->setClearButtonEnabled(true);
    m_search->setMinimumHeight(28);
    m_search->setMinimumWidth(180);
    m_search->setMaximumWidth(230);

    m_pauseBtn = new QPushButton(QStringLiteral("暂停"), panel);
    m_pauseBtn->setCheckable(true);
    m_pauseBtn->setMinimumHeight(28);
    m_pauseBtn->setToolTip(QStringLiteral("暂停向表格追加新日志（期间条目进入缓冲，继续时一次性补入）"));

    m_clearBtn = new QPushButton(QStringLiteral("清空"), panel);
    m_clearBtn->setMinimumHeight(28);
    m_clearBtn->setToolTip(QStringLiteral("清空日志表与暂停缓冲（不影响质量统计）"));

    m_exportBtn = new QPushButton(QStringLiteral("导出 CSV"), panel);
    m_exportBtn->setMinimumHeight(28);
    m_exportBtn->setToolTip(QStringLiteral("把当前筛选结果按显示顺序导出为 CSV（UTF-8 带 BOM，含原始报文）"));

    QHBoxLayout *toolRow = new QHBoxLayout;
    toolRow->setContentsMargins(0, 0, 0, 0);
    toolRow->setSpacing(6);
    toolRow->addWidget(title);
    toolRow->addSpacing(2);
    toolRow->addWidget(hint);
    toolRow->addStretch(1);
    toolRow->addWidget(makeFilter(QStringLiteral("方向")));
    toolRow->addWidget(m_dirCombo);
    toolRow->addWidget(makeFilter(QStringLiteral("级别")));
    toolRow->addWidget(m_levelCombo);
    toolRow->addWidget(makeFilter(QStringLiteral("设备")));
    toolRow->addWidget(m_deviceCombo);
    toolRow->addWidget(m_search);
    toolRow->addWidget(m_pauseBtn);
    toolRow->addWidget(m_clearBtn);
    toolRow->addWidget(m_exportBtn);

    // 日志表 + 详情
    m_model = new LogTableModel(this);
    m_proxy = new LogFilterProxyModel(this);
    m_proxy->setSourceModel(m_model);

    m_logTable = new QTableView(panel);
    m_logTable->setModel(m_proxy);
    m_logTable->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_logTable->setSelectionMode(QAbstractItemView::SingleSelection);
    m_logTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_logTable->setAlternatingRowColors(true);
    m_logTable->setShowGrid(false);
    m_logTable->setWordWrap(false);
    m_logTable->setSortingEnabled(false); // 固定按时间顺序，最新在最下面
    m_logTable->verticalHeader()->setVisible(false);
    m_logTable->verticalHeader()->setDefaultSectionSize(24);
    m_logTable->horizontalHeader()->setHighlightSections(false);
    m_logTable->horizontalHeader()->setStretchLastSection(false);
    m_logTable->setColumnWidth(LogTableModel::ColTime, 94);
    m_logTable->setColumnWidth(LogTableModel::ColDir, 48);
    m_logTable->setColumnWidth(LogTableModel::ColLevel, 48);
    m_logTable->setColumnWidth(LogTableModel::ColDevice, 88);
    m_logTable->setColumnWidth(LogTableModel::ColType, 98);
    m_logTable->horizontalHeader()->setSectionResizeMode(LogTableModel::ColSummary,
                                                         QHeaderView::Stretch);
    m_logTable->horizontalHeader()->setSectionResizeMode(LogTableModel::ColBytes,
                                                         QHeaderView::Fixed);
    m_logTable->setColumnWidth(LogTableModel::ColBytes, 56);

    QSplitter *logSplit = new QSplitter(Qt::Horizontal, panel);
    logSplit->setChildrenCollapsible(false);
    logSplit->addWidget(m_logTable);
    logSplit->addWidget(buildDetailPanel());
    logSplit->setStretchFactor(0, 3);
    logSplit->setStretchFactor(1, 1);
    logSplit->setSizes(QList<int>() << 900 << 440);

    lay->addLayout(toolRow);
    lay->addWidget(logSplit, 1);

    connect(m_dirCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            [this](int) { onFilterChanged(); });
    connect(m_levelCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            [this](int) { onFilterChanged(); });
    connect(m_deviceCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            [this](int) { onFilterChanged(); });
    connect(m_search, &QLineEdit::textChanged, this, [this](const QString &) { onFilterChanged(); });
    connect(m_pauseBtn, &QPushButton::toggled, this, &CommLogPage::onTogglePause);
    connect(m_clearBtn, &QPushButton::clicked, this, &CommLogPage::onClearClicked);
    connect(m_exportBtn, &QPushButton::clicked, this, &CommLogPage::onExportClicked);

    return panel;
}

QWidget *CommLogPage::buildDetailPanel()
{
    QFrame *frame = new QFrame(this);
    frame->setObjectName(QStringLiteral("detailCard"));
    frame->setStyleSheet(QLatin1String(kDetailStyle));

    QLabel *title = new QLabel(QStringLiteral("报文详情"), frame);
    title->setStyleSheet(QStringLiteral("font-size: 13px; font-weight: 600;"));
    m_detailMeta = new QLabel(QStringLiteral("未选中日志条目"), frame);
    m_detailMeta->setObjectName(QStringLiteral("hintLabel"));
    m_detailMeta->setWordWrap(true);
    m_detailMeta->setTextInteractionFlags(Qt::TextSelectableByMouse);

    m_detailRaw = new QPlainTextEdit(frame);
    m_detailRaw->setReadOnly(true);
    m_detailRaw->setLineWrapMode(QPlainTextEdit::NoWrap);
    m_detailRaw->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));

    QVBoxLayout *lay = new QVBoxLayout(frame);
    lay->setContentsMargins(10, 8, 10, 8);
    lay->setSpacing(4);
    lay->addWidget(title);
    lay->addWidget(m_detailMeta);
    lay->addWidget(m_detailRaw, 1);
    return frame;
}

// ---------------- 对外入口 ----------------

void CommLogPage::appendEntry(const LogEntry &entry)
{
    if (m_paused) {
        if (m_pending.size() >= kMaxPending)
            m_pending.remove(0, kMaxPending / 10);
        m_pending.append(entry);
        m_pendingLabel->setText(
            QStringLiteral("已暂停 · 待显示 %1 条").arg(grouped(m_pending.size())));
        m_pendingLabel->setVisible(true);
        return;
    }

    if (isVisible()) {
        // 追加前视图在底部才自动跟随；页签隐藏时滚动条范围不更新，沿用隐藏前的状态
        const QScrollBar *sb = m_logTable->verticalScrollBar();
        m_followTail = sb->value() >= sb->maximum() - 4;
    }
    m_model->append(entry);
    refreshCounters();
    if (m_followTail || m_logTable->model()->rowCount() <= 1)
        m_logTable->scrollToBottom();
}

void CommLogPage::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    if (m_followTail && !m_paused) {
        QTimer::singleShot(0, this, [this]() { m_logTable->scrollToBottom(); });
    }
}

void CommLogPage::clearLog()
{
    m_model->clear();
    m_pending.clear();
    m_pendingLabel->setVisible(false);
    m_followTail = true;
    refreshCounters();
    clearDetail();
}

// ---------------- 槽 ----------------

void CommLogPage::onTick()
{
    refreshQuality();
    refreshKpi();
    refreshDeviceFilter();
}

void CommLogPage::onFilterChanged()
{
    m_proxy->setDirectionFilter(m_dirCombo->currentData().toInt());
    m_proxy->setLevelFilter(m_levelCombo->currentData().toInt());
    m_proxy->setDeviceFilter(m_deviceCombo->currentData().toString());
    m_proxy->setKeyword(m_search->text());
    refreshCounters();
    refreshDetail(); // 选中行可能已被过滤掉
    // 改筛选条件后直接定位到最新一条匹配记录，之后的新日志才能继续自动跟随到底部
    m_followTail = true;
    m_logTable->scrollToBottom();
}

void CommLogPage::onTogglePause(bool paused)
{
    m_paused = paused;
    m_pauseBtn->setText(paused ? QStringLiteral("继续") : QStringLiteral("暂停"));
    if (paused) {
        m_pendingLabel->setText(QStringLiteral("已暂停 · 待显示 %1 条").arg(grouped(m_pending.size())));
        m_pendingLabel->setVisible(true);
    } else {
        flushPending();
        m_pendingLabel->setVisible(false);
        m_followTail = true;
        m_logTable->scrollToBottom();
    }
}

void CommLogPage::onClearClicked()
{
    clearLog();
}

void CommLogPage::onResetStats()
{
    m_stats->reset(QDateTime::currentMSecsSinceEpoch());
    refreshDeviceFilter(); // 设备列表清空（无设备时会切回“全部设备”）
    refreshQuality();
    refreshKpi();
}

void CommLogPage::onSelectionChanged()
{
    refreshDetail();
}

void CommLogPage::onExportClicked()
{
    // 导出当前筛选结果（与屏幕显示的行、顺序一致）
    const int rows = m_proxy->rowCount();
    if (rows <= 0) {
        emit notice(QStringLiteral("通信日志导出失败：当前筛选结果为空，无可导出条目"));
        return;
    }

    const QString dirPath = QCoreApplication::applicationDirPath() + QStringLiteral("/data/exports");
    QDir().mkpath(dirPath);
    const QString suggested = dirPath + QStringLiteral("/commlog_%1.csv")
                                            .arg(QDateTime::currentDateTime().toString(
                                                QStringLiteral("yyyyMMdd_HHmmss")));
    QString path = QFileDialog::getSaveFileName(this, QStringLiteral("导出通信日志（CSV，UTF-8 带 BOM）"),
                                                suggested, QStringLiteral("CSV 文件 (*.csv)"));
    if (path.isEmpty())
        return;
    if (!path.endsWith(QStringLiteral(".csv"), Qt::CaseInsensitive))
        path += QStringLiteral(".csv");

    QByteArray out("\xEF\xBB\xBF", 3);
    out += QStringLiteral("时间,方向,级别,设备,类型,字节,摘要,原始报文\r\n").toUtf8();
    for (int r = 0; r < rows; ++r) {
        const QModelIndex src = m_proxy->mapToSource(m_proxy->index(r, 0));
        const LogEntry e = m_model->entryAt(src.row());
        const QString time = QDateTime::fromMSecsSinceEpoch(e.ms)
                                 .toString(QStringLiteral("yyyy-MM-dd HH:mm:ss.zzz"));
        QStringList cols;
        cols << time
             << LogTableModel::directionText(e.direction)
             << LogTableModel::levelText(e.level)
             << csvEscape(e.deviceId)
             << csvEscape(e.type)
             << (e.bytes > 0 ? QString::number(e.bytes) : QString())
             << csvEscape(e.summary)
             << csvEscape(e.raw);
        out += cols.join(QLatin1Char(',')).toUtf8();
        out += "\r\n";
    }

    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        emit notice(QStringLiteral("通信日志导出失败：%1（%2）")
                        .arg(f.errorString(), QDir::toNativeSeparators(path)));
        return;
    }
    const qint64 written = f.write(out);
    f.close();
    if (written != out.size()) {
        emit notice(QStringLiteral("通信日志导出失败：写入不完整（%1 / %2 字节）")
                        .arg(written).arg(out.size()));
        return;
    }
    emit notice(QStringLiteral("通信日志已导出 %1 条 → %2")
                    .arg(grouped(rows), QDir::toNativeSeparators(path)));
}

// ---------------- 内部刷新 ----------------

void CommLogPage::setCard(int index, const QString &value, const QString &sub,
                          const QString &valueColor)
{
    if (index < 0 || index >= m_cards.size())
        return;
    const QString color = valueColor.isEmpty() ? QStringLiteral("#111827") : valueColor;
    m_cards[index].value->setText(value);
    m_cards[index].value->setStyleSheet(
        QStringLiteral("font-size: 18px; font-weight: 700; color: %1;").arg(color));
    m_cards[index].sub->setText(sub);
}

void CommLogPage::refreshQuality()
{
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    const QVector<DeviceQuality> rows = m_stats->devices();
    int online = 0;
    for (const DeviceQuality &d : rows) {
        if (d.online)
            ++online;
    }
    m_qualityModel->setDevices(rows, now);

    const QualityTotals &t = m_stats->totals();
    m_qualityCountLabel->setText(QStringLiteral("设备 %1 台 · 在线 %2 · 收帧 %3 · 异常 %4")
                                     .arg(rows.size())
                                     .arg(online)
                                     .arg(grouped(t.rxFrames))
                                     .arg(grouped(t.badFrames)));
}

void CommLogPage::refreshKpi()
{
    if (m_cards.size() < 6)
        return;
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    const QualityTotals &t = m_stats->totals();

    // 1 接收帧
    const double rxFps = m_stats->rxFramesPerSec(now);
    const double txFps = m_stats->txFramesPerSec(now);
    const qint64 avgLen = t.rxFrames > 0 ? t.rxBytes / t.rxFrames : 0;
    setCard(0, QStringLiteral("%1 帧").arg(grouped(t.rxFrames)),
            QStringLiteral("%1 帧/s · 平均 %2/帧")
                .arg(rxFps, 0, 'f', 1)
                .arg(QualityStats::formatBytes(avgLen)));

    // 2 发送帧
    setCard(1, QStringLiteral("%1 帧").arg(grouped(t.txFrames)),
            QStringLiteral("%1 帧/s · 累计 %2")
                .arg(txFps, 0, 'f', 1)
                .arg(QualityStats::formatBytes(t.txBytes)));

    // 3 非法 / 异常帧
    QString badSub;
    if (t.rxFrames > 0) {
        const double pct = 100.0 * static_cast<double>(t.badFrames) / t.rxFrames;
        const double permille = 1000.0 * static_cast<double>(t.badFrames) / t.rxFrames;
        badSub = QStringLiteral("占接收 %1% · 每千帧 %2 次").arg(pct, 0, 'f', 2).arg(permille, 0, 'f', 1);
    } else if (t.badFrames > 0) {
        badSub = QStringLiteral("尚无合法接收帧");
    } else {
        badSub = QStringLiteral("无非法或异常帧");
    }
    setCard(2, QStringLiteral("%1 帧").arg(grouped(t.badFrames)), badSub,
            t.badFrames > 0 ? QStringLiteral("#b91c1c")
                            : (t.rxFrames > 0 ? QStringLiteral("#15803d") : QString()));

    // 4 序号完整率
    if (t.telemetryTotal() > 0) {
        const QString color = t.seqLost == 0 ? QStringLiteral("#15803d")
                                             : (t.lossRate() >= 0.05 ? QStringLiteral("#b91c1c")
                                                                     : QStringLiteral("#b45309"));
        setCard(3, QualityStats::formatPercent(t.completeness()),
                QStringLiteral("收到 %1 · 丢失 %2 · 重复 %3 · 乱序 %4")
                    .arg(grouped(t.telemetry), grouped(t.seqLost), grouped(t.seqDup),
                         grouped(t.seqOutOfOrder)),
                color);
    } else {
        setCard(3, QStringLiteral("—"), QStringLiteral("尚未收到 telemetry 遥测帧"));
    }

    // 5 命令往返时延
    if (t.rttCount > 0) {
        setCard(4, QStringLiteral("%1 ms").arg(t.avgRttMs(), 0, 'f', 1),
                QStringLiteral("最近 %1 ms · 最大 %2 ms · %3 次 ack")
                    .arg(t.rttLastMs).arg(t.rttMaxMs).arg(t.rttCount),
                t.avgRttMs() > 500.0 ? QStringLiteral("#b45309") : QStringLiteral("#15803d"));
    } else {
        setCard(4, QStringLiteral("—"), QStringLiteral("暂无 ack（下发命令后统计）"));
    }

    // 6 在线设备
    const QVector<DeviceQuality> rows = m_stats->devices();
    int online = 0;
    for (const DeviceQuality &d : rows) {
        if (d.online)
            ++online;
    }
    QString onlineColor;
    if (!rows.isEmpty())
        onlineColor = (online == rows.size()) ? QStringLiteral("#15803d") : QStringLiteral("#b45309");
    setCard(5, QStringLiteral("%1 / %2 台").arg(online).arg(rows.size()),
            QStringLiteral("会话 %1 次 · 掉线 %2 次（超时 %3）")
                .arg(t.sessions).arg(t.offlineCount).arg(t.timeoutOffline),
            onlineColor);
}

void CommLogPage::refreshDeviceFilter()
{
    const QString keep = m_deviceCombo->currentData().toString();
    QStringList devices;
    const QVector<DeviceQuality> rows = m_stats->devices();
    for (const DeviceQuality &d : rows)
        devices << d.deviceId;

    QStringList current;
    for (int i = 0; i < m_deviceCombo->count(); ++i) {
        const QString v = m_deviceCombo->itemData(i).toString();
        if (!v.isEmpty())
            current << v;
    }
    if (current == devices && (keep.isEmpty() || devices.contains(keep)))
        return; // 设备列表没变，不重建（避免打断用户正在操作的下拉框）

    {
        QSignalBlocker blocker(m_deviceCombo);
        m_deviceCombo->clear();
        m_deviceCombo->addItem(QStringLiteral("全部设备"), QString());
        for (const QString &id : devices)
            m_deviceCombo->addItem(id, id);
        const int idx = m_deviceCombo->findData(keep);
        m_deviceCombo->setCurrentIndex(idx >= 0 ? idx : 0);
    }
    if (m_deviceCombo->currentData().toString() != keep)
        onFilterChanged();
}

void CommLogPage::refreshCounters()
{
    m_logCountLabel->setText(QStringLiteral("日志 %1 条（筛选后 %2 条 · 上限约 %3）")
                                 .arg(grouped(m_model->count()), grouped(m_proxy->rowCount()),
                                      grouped(LogTableModel::kMaxRows)));
}

void CommLogPage::refreshDetail()
{
    const QModelIndex cur = m_logTable->currentIndex();
    if (!cur.isValid() || !m_logTable->selectionModel()
         || !m_logTable->selectionModel()->hasSelection()) {
        clearDetail();
        return;
    }
    const QModelIndex src = m_proxy->mapToSource(cur);
    if (!src.isValid()) {
        clearDetail();
        return;
    }
    const LogEntry e = m_model->entryAt(src.row());
    if (e.ms <= 0 && e.type.isEmpty() && e.summary.isEmpty()) {
        clearDetail();
        return;
    }

    const QString time = QDateTime::fromMSecsSinceEpoch(e.ms)
                             .toString(QStringLiteral("yyyy-MM-dd HH:mm:ss.zzz"));
    m_detailMeta->setText(QStringLiteral("%1　%2　%3　设备 %4　类型 %5　%6")
                              .arg(time, LogTableModel::directionText(e.direction),
                                   LogTableModel::levelText(e.level),
                                   e.deviceId.isEmpty() ? QStringLiteral("—") : e.deviceId,
                                   e.type,
                                   e.bytes > 0 ? QStringLiteral("%1 字节").arg(e.bytes)
                                               : QStringLiteral("系统条目")));
    m_detailRaw->setPlainText(e.raw.isEmpty() ? e.summary : e.raw);
}

void CommLogPage::clearDetail()
{
    m_detailMeta->setText(QStringLiteral("未选中日志条目"));
    m_detailRaw->clear();
    m_detailRaw->setPlaceholderText(QStringLiteral("在左侧日志表选中一行，查看摘要与原始报文"));
}

void CommLogPage::flushPending()
{
    if (m_pending.isEmpty())
        return;
    m_model->appendBatch(m_pending);
    m_pending.clear();
    refreshCounters();
}
