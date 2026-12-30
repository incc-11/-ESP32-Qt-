#include "alarmcenterpage.h"

#include "core/alarmmanager.h"
#include "model/alarmtablemodel.h"

#include <QComboBox>
#include <QFrame>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QItemSelectionModel>
#include <QLabel>
#include <QPushButton>
#include <QSignalBlocker>
#include <QTableView>
#include <QVBoxLayout>

namespace {

const char *kColorGray   = "#6b7280";
const char *kColorAmber  = "#b45309";
const char *kColorRed    = "#b91c1c";

QLabel *makePill(const QString &text, const QString &fg, const QString &bg,
                 const QString &border, QWidget *parent)
{
    QLabel *l = new QLabel(text, parent);
    l->setStyleSheet(QStringLiteral(
        "color: %1; background: %2; border: 1px solid %3; border-radius: 4px;"
        " padding: 2px 8px;").arg(fg, bg, border));
    return l;
}

} // namespace

AlarmCenterPage::AlarmCenterPage(AlarmManager *manager, QWidget *parent)
    : QWidget(parent)
    , m_manager(manager)
{
    buildUi();

    m_model->setRecords(m_manager->alarms());
    refreshDeviceFilter();
    refreshCounters();
    refreshThresholdHint();
    updateAckButton();

    connect(m_manager, &AlarmManager::alarmTriggered, this, &AlarmCenterPage::onAlarmTriggered);
    connect(m_manager, &AlarmManager::alarmUpdated, this, &AlarmCenterPage::onAlarmUpdated);
    connect(m_manager, &AlarmManager::countsChanged, this, &AlarmCenterPage::onCountsChanged);
    connect(m_manager, &AlarmManager::historyLoaded, this, &AlarmCenterPage::onHistoryLoaded);
    connect(m_manager, &AlarmManager::thresholdsChanged, this,
            &AlarmCenterPage::onThresholdsChanged);
    connect(m_table->selectionModel(), &QItemSelectionModel::currentRowChanged, this,
            [this](const QModelIndex &, const QModelIndex &) { onSelectionChanged(); });
}

void AlarmCenterPage::buildUi()
{
    // ---- 标题行 + 计数徽标 ----
    QLabel *title = new QLabel(QStringLiteral("告警中心"), this);
    title->setStyleSheet(QStringLiteral("font-size: 14px; font-weight: 600;"));
    QLabel *hint = new QLabel(
        QStringLiteral("本地规则（阈值 + 迟滞）与设备上报 event 双通道 · 确认只标记“已确认”，"
                       "数值回落或设备 cleared 才恢复"),
        this);
    hint->setObjectName(QStringLiteral("hintLabel"));

    m_activePill = makePill(QStringLiteral("活动 0"), QLatin1String(kColorRed),
                            QStringLiteral("#fee2e2"), QStringLiteral("#fca5a5"), this);
    m_activePill->setToolTip(QStringLiteral("活动告警 = 未确认 + 已确认未恢复"));
    m_unackedPill = makePill(QStringLiteral("未确认 0"), QLatin1String(kColorAmber),
                             QStringLiteral("#fef3c7"), QStringLiteral("#fcd34d"), this);
    m_clearedPill = makePill(QStringLiteral("已恢复 0"), QStringLiteral("#4b5563"),
                             QStringLiteral("#f3f4f6"), QStringLiteral("#d1d5db"), this);
    m_totalLabel = new QLabel(QStringLiteral("累计 0 条"), this);
    m_totalLabel->setObjectName(QStringLiteral("hintLabel"));

    QHBoxLayout *titleRow = new QHBoxLayout;
    titleRow->setContentsMargins(0, 0, 0, 0);
    titleRow->setSpacing(8);
    titleRow->addWidget(title);
    titleRow->addSpacing(4);
    titleRow->addWidget(hint);
    titleRow->addStretch(1);
    titleRow->addWidget(m_activePill);
    titleRow->addWidget(m_unackedPill);
    titleRow->addWidget(m_clearedPill);
    titleRow->addWidget(m_totalLabel);

    // ---- 筛选 + 操作 ----
    auto makeLabel = [this](const QString &text) {
        QLabel *l = new QLabel(text, this);
        l->setObjectName(QStringLiteral("filterLabel"));
        return l;
    };

    m_modeCombo = new QComboBox(this);
    m_modeCombo->addItem(QStringLiteral("活动告警（含已确认）"), AlarmFilterProxyModel::ModeActive);
    m_modeCombo->addItem(QStringLiteral("仅未确认"), AlarmFilterProxyModel::ModeUnacked);
    m_modeCombo->addItem(QStringLiteral("已恢复"), AlarmFilterProxyModel::ModeCleared);
    m_modeCombo->addItem(QStringLiteral("全部"), AlarmFilterProxyModel::ModeAll);
    m_modeCombo->setMinimumHeight(28);
    m_modeCombo->setMinimumWidth(170);

    m_deviceCombo = new QComboBox(this);
    m_deviceCombo->addItem(QStringLiteral("全部设备"), QString());
    m_deviceCombo->setMinimumHeight(28);
    m_deviceCombo->setMinimumWidth(130);

    m_severityCombo = new QComboBox(this);
    m_severityCombo->addItem(QStringLiteral("全部级别"), -1);
    m_severityCombo->addItem(QStringLiteral("严重"), static_cast<int>(AlarmSeverity::Critical));
    m_severityCombo->addItem(QStringLiteral("警告"), static_cast<int>(AlarmSeverity::Warning));
    m_severityCombo->setMinimumHeight(28);
    m_severityCombo->setMinimumWidth(110);

    m_ackBtn = new QPushButton(QStringLiteral("确认选中"), this);
    m_ackBtn->setMinimumHeight(28);
    m_ackBtn->setMinimumWidth(92);
    m_ackBtn->setToolTip(QStringLiteral("把选中的未确认活动告警标记为“已确认”（不改变活动状态）"));
    m_ackBtn->setStyleSheet(QStringLiteral(
        "QPushButton { padding: 4px 14px; background: #2563eb; color: white; border: none;"
        " border-radius: 4px; }"
        "QPushButton:hover { background: #1d4ed8; }"
        "QPushButton:disabled { background: #e5e7eb; color: #9ca3af; }"));

    m_ackAllBtn = new QPushButton(QStringLiteral("全部确认"), this);
    m_ackAllBtn->setMinimumHeight(28);
    m_ackAllBtn->setMinimumWidth(92);
    m_ackAllBtn->setToolTip(QStringLiteral("一次确认所有未确认的活动告警"));

    QHBoxLayout *filterRow = new QHBoxLayout;
    filterRow->setContentsMargins(0, 0, 0, 0);
    filterRow->setSpacing(8);
    filterRow->addWidget(makeLabel(QStringLiteral("视图")));
    filterRow->addWidget(m_modeCombo);
    filterRow->addSpacing(6);
    filterRow->addWidget(makeLabel(QStringLiteral("设备")));
    filterRow->addWidget(m_deviceCombo);
    filterRow->addSpacing(6);
    filterRow->addWidget(makeLabel(QStringLiteral("级别")));
    filterRow->addWidget(m_severityCombo);
    filterRow->addStretch(1);
    filterRow->addWidget(m_ackBtn);
    filterRow->addWidget(m_ackAllBtn);

    // ---- 当前生效阈值 ----
    QFrame *thresholdCard = new QFrame(this);
    thresholdCard->setObjectName(QStringLiteral("thresholdCard"));
    thresholdCard->setStyleSheet(QStringLiteral(
        "QFrame#thresholdCard { background: #f9fafb; border: 1px solid #e5e7eb;"
        " border-radius: 6px; }"));
    QLabel *thresholdTag = new QLabel(QStringLiteral("当前生效阈值"), thresholdCard);
    thresholdTag->setObjectName(QStringLiteral("filterLabel"));
    m_thresholdLabel = new QLabel(thresholdCard);
    m_thresholdLabel->setObjectName(QStringLiteral("thresholdLabel"));
    m_thresholdLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_thresholdLabel->setWordWrap(false);
    QLabel *thresholdHint = new QLabel(
        QStringLiteral("由“设备控制”页 set_threshold 下发，设备 ack 成功后同步"), thresholdCard);
    thresholdHint->setObjectName(QStringLiteral("hintLabel"));
    QHBoxLayout *thresholdLayout = new QHBoxLayout(thresholdCard);
    thresholdLayout->setContentsMargins(10, 6, 10, 6);
    thresholdLayout->setSpacing(8);
    thresholdLayout->addWidget(thresholdTag);
    thresholdLayout->addWidget(m_thresholdLabel, 1);
    thresholdLayout->addWidget(thresholdHint);

    // ---- 告警表 ----
    m_model = new AlarmTableModel(this);
    m_proxy = new AlarmFilterProxyModel(this);
    m_proxy->setSourceModel(m_model);

    m_table = new QTableView(this);
    m_table->setModel(m_proxy);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setSelectionMode(QAbstractItemView::SingleSelection);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->setAlternatingRowColors(true);
    m_table->setShowGrid(false);
    m_table->setWordWrap(false);
    m_table->setSortingEnabled(false); // 固定“最新在前”
    m_table->verticalHeader()->setVisible(false);
    m_table->verticalHeader()->setDefaultSectionSize(28);
    m_table->horizontalHeader()->setHighlightSections(false);
    m_table->setColumnWidth(AlarmTableModel::ColState, 78);
    m_table->setColumnWidth(AlarmTableModel::ColStarted, 72);
    m_table->setColumnWidth(AlarmTableModel::ColDevice, 88);
    m_table->horizontalHeader()->setSectionResizeMode(AlarmTableModel::ColAlarm,
                                                      QHeaderView::Stretch);
    m_table->setColumnWidth(AlarmTableModel::ColSeverity, 56);
    m_table->setColumnWidth(AlarmTableModel::ColValue, 88);
    m_table->setColumnWidth(AlarmTableModel::ColPeak, 88);
    m_table->setColumnWidth(AlarmTableModel::ColThreshold, 96);
    m_table->setColumnWidth(AlarmTableModel::ColDuration, 84);
    m_table->setColumnWidth(AlarmTableModel::ColAcked, 72);
    m_table->setColumnWidth(AlarmTableModel::ColEnded, 72);
    m_table->setColumnWidth(AlarmTableModel::ColSource, 82);

    QVBoxLayout *root = new QVBoxLayout(this);
    root->setContentsMargins(10, 8, 10, 8);
    root->setSpacing(8);
    root->addLayout(titleRow);
    root->addLayout(filterRow);
    root->addWidget(thresholdCard);
    root->addWidget(m_table, 1);

    connect(m_modeCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            &AlarmCenterPage::onFilterChanged);
    connect(m_deviceCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            &AlarmCenterPage::onFilterChanged);
    connect(m_severityCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            &AlarmCenterPage::onFilterChanged);
    connect(m_ackBtn, &QPushButton::clicked, this, &AlarmCenterPage::onAckSelected);
    connect(m_ackAllBtn, &QPushButton::clicked, this, &AlarmCenterPage::onAckAll);
}

// ---------------- 槽 ----------------

void AlarmCenterPage::onAlarmTriggered(const AlarmRecord &rec)
{
    m_model->addRecord(rec);
    refreshDeviceFilter(); // 新设备首次告警时补进筛选下拉
    updateAckButton();
}

void AlarmCenterPage::onAlarmUpdated(const AlarmRecord &rec)
{
    m_model->updateRecord(rec);
    updateAckButton();
}

void AlarmCenterPage::onCountsChanged(int active, int unacked, int cleared)
{
    Q_UNUSED(active)
    Q_UNUSED(unacked)
    Q_UNUSED(cleared)
    refreshCounters();
    updateAckButton();
}

void AlarmCenterPage::onHistoryLoaded(int total, int closedStale)
{
    Q_UNUSED(total)
    Q_UNUSED(closedStale)
    m_model->setRecords(m_manager->alarms());
    refreshDeviceFilter();
    refreshCounters();
    refreshThresholdHint();
    updateAckButton();
}

void AlarmCenterPage::onThresholdsChanged(const QString &deviceId)
{
    Q_UNUSED(deviceId)
    refreshThresholdHint();
}

void AlarmCenterPage::onSelectionChanged()
{
    updateAckButton();
}

void AlarmCenterPage::onAckSelected()
{
    const QString id = currentAlarmId();
    if (id.isEmpty())
        return;
    if (!m_manager->acknowledge(id))
        updateAckButton(); // 选中项已不是“未确认的活动告警”
}

void AlarmCenterPage::onAckAll()
{
    m_manager->acknowledgeAll();
}

void AlarmCenterPage::onFilterChanged()
{
    m_proxy->setMode(static_cast<AlarmFilterProxyModel::Mode>(
        m_modeCombo->currentData().toInt()));
    m_proxy->setDeviceFilter(m_deviceCombo->currentData().toString());
    m_proxy->setSeverityFilter(m_severityCombo->currentData().toInt());
    refreshThresholdHint();
    updateAckButton();
}

// ---------------- 内部刷新 ----------------

void AlarmCenterPage::refreshCounters()
{
    m_activePill->setText(QStringLiteral("活动 %1").arg(m_manager->activeCount()));
    m_unackedPill->setText(QStringLiteral("未确认 %1").arg(m_manager->unackedCount()));
    m_clearedPill->setText(QStringLiteral("已恢复 %1").arg(m_manager->clearedCount()));
    m_totalLabel->setText(QStringLiteral("累计 %1 条").arg(m_manager->totalCount()));
}

void AlarmCenterPage::refreshThresholdHint()
{
    const QString dev = m_deviceCombo->currentData().toString();
    const AlarmManager::Thresholds t = m_manager->thresholdsOf(dev);
    const QString rule = QStringLiteral("温度 > %1 · 湿度 > %2 · CO₂ > %3")
                             .arg(AlarmManager::formatValue(QStringLiteral("temp"), t.tempHigh, true),
                                  AlarmManager::formatValue(QStringLiteral("humi"), t.humiHigh, true),
                                  AlarmManager::formatValue(QStringLiteral("co2"), t.co2High, true));
    const QString hyst = QStringLiteral("迟滞 %1 / %2 / %3（回落到 上限−迟滞 以下才恢复）")
                             .arg(AlarmManager::formatValue(QStringLiteral("temp"),
                                                            AlarmManager::hysteresisFor(QStringLiteral("temp")), true),
                                  AlarmManager::formatValue(QStringLiteral("humi"),
                                                            AlarmManager::hysteresisFor(QStringLiteral("humi")), true),
                                  AlarmManager::formatValue(QStringLiteral("co2"),
                                                            AlarmManager::hysteresisFor(QStringLiteral("co2")), true));
    if (dev.isEmpty()) {
        m_thresholdLabel->setText(QStringLiteral("未选择具体设备（默认规则）：%1 ｜ %2")
                                      .arg(rule, hyst));
    } else {
        m_thresholdLabel->setText(QStringLiteral("%1：%2 ｜ %3").arg(dev, rule, hyst));
    }
    m_thresholdLabel->setToolTip(
        QStringLiteral("超过上限触发告警；回落到“上限 − 迟滞”以下恢复（防抖）。\n"
                       "严重级别：当前值 ≥ 上限 + 严重余量（温度 +3.0 ℃ / 湿度 +8.0 % / CO₂ +300 ppm）。\n"
                       "阈值来源：默认值，或 set_threshold 下发并收到设备 ack 成功后的设备级覆盖。"));
}

void AlarmCenterPage::refreshDeviceFilter()
{
    const QString keep = m_deviceCombo->currentData().toString();
    QSignalBlocker blocker(m_deviceCombo);
    m_deviceCombo->clear();
    m_deviceCombo->addItem(QStringLiteral("全部设备"), QString());
    const QStringList ids = m_manager->deviceIds();
    for (const QString &id : ids)
        m_deviceCombo->addItem(id, id);
    const int idx = m_deviceCombo->findData(keep);
    m_deviceCombo->setCurrentIndex(idx >= 0 ? idx : 0);
}

QString AlarmCenterPage::currentAlarmId() const
{
    if (!m_table || !m_table->selectionModel())
        return QString();
    const QModelIndex cur = m_table->selectionModel()->currentIndex();
    if (!cur.isValid())
        return QString();
    const QModelIndex src = m_proxy->mapToSource(cur);
    return m_model->alarmIdAt(src.row());
}

void AlarmCenterPage::updateAckButton()
{
    const QString id = currentAlarmId();
    const AlarmRecord rec = id.isEmpty() ? AlarmRecord() : m_manager->alarmById(id);
    m_ackBtn->setEnabled(!id.isEmpty() && rec.state == AlarmState::Active);
    m_ackAllBtn->setEnabled(m_manager->unackedCount() > 0);
}
