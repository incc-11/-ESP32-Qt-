#include "devicecontrolpage.h"

#include "core/commandmanager.h"
#include "model/commandlogmodel.h"

#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFrame>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QJsonObject>
#include <QLabel>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QStringList>
#include <QTableView>
#include <QVBoxLayout>

namespace {

const char *kColorGray   = "#6b7280";
const char *kColorAmber  = "#b45309";
const char *kColorGreen  = "#15803d";
const char *kColorRed    = "#b91c1c";

} // namespace

DeviceControlPage::DeviceControlPage(CommandManager *manager, QWidget *parent)
    : QWidget(parent)
    , m_manager(manager)
{
    buildUi();

    connect(m_manager, &CommandManager::commandQueued, this, &DeviceControlPage::onCommandQueued);
    connect(m_manager, &CommandManager::commandFinished, this, &DeviceControlPage::onCommandFinished);
    connect(m_manager, &CommandManager::pendingChanged, this, &DeviceControlPage::onPendingChanged);

    refreshDeviceHint();
    refreshResendButton();
}

void DeviceControlPage::buildUi()
{
    // ---- 标题行 ----
    QLabel *title = new QLabel(QStringLiteral("设备控制"), this);
    title->setStyleSheet(QStringLiteral("font-size: 14px; font-weight: 600;"));
    QLabel *hint = new QLabel(
        QStringLiteral("命令经 NetThread 下发 · 设备回 ack 后按 cmd_id 配对 · 3 s 未收到 ack 判超时，可点“重试上次”重发"),
        this);
    hint->setObjectName(QStringLiteral("hintLabel"));

    m_pendingLabel = new QLabel(QStringLiteral("空闲"), this);
    m_pendingLabel->setObjectName(QStringLiteral("controlPending"));

    QHBoxLayout *titleRow = new QHBoxLayout;
    titleRow->setContentsMargins(0, 0, 0, 0);
    titleRow->addWidget(title);
    titleRow->addSpacing(12);
    titleRow->addWidget(hint);
    titleRow->addStretch(1);
    titleRow->addWidget(m_pendingLabel);

    // ---- 目标设备 ----
    QGroupBox *targetBox = new QGroupBox(
        QStringLiteral("目标设备（跟随“实时监控”页设备表的选中行，也可在此下拉切换）"), this);
    m_deviceCombo = new QComboBox(targetBox);
    m_deviceCombo->setMinimumWidth(190);
    m_deviceCombo->setMinimumHeight(28);
    m_deviceCombo->addItem(QStringLiteral("（暂无设备）"), QString());
    connect(m_deviceCombo, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, &DeviceControlPage::onDeviceChanged);

    m_deviceHint = new QLabel(targetBox);
    m_deviceHint->setObjectName(QStringLiteral("deviceHint"));

    m_resendBtn = new QPushButton(QStringLiteral("重试上次"), targetBox);
    m_resendBtn->setMinimumHeight(28);
    m_resendBtn->setMinimumWidth(96);
    m_resendBtn->setToolTip(QStringLiteral("沿用上一条命令的参数重新下发（新的 cmd_id，尝试次数 +1）"));
    connect(m_resendBtn, &QPushButton::clicked, this, &DeviceControlPage::onResend);

    QLabel *targetLabel = new QLabel(QStringLiteral("设备"), targetBox);
    targetLabel->setObjectName(QStringLiteral("filterLabel"));
    QHBoxLayout *targetRow = new QHBoxLayout(targetBox);
    targetRow->setContentsMargins(10, 8, 10, 8);
    targetRow->setSpacing(8);
    targetRow->addWidget(targetLabel);
    targetRow->addWidget(m_deviceCombo);
    targetRow->addSpacing(4);
    targetRow->addWidget(m_deviceHint, 1);
    targetRow->addWidget(m_resendBtn);

    // ---- 下发区：左 = 采样周期，右 = 告警阈值 ----
    QGroupBox *periodBox = new QGroupBox(QStringLiteral("采样周期（set_sample_period）"), this);
    QLabel *periodNote = new QLabel(
        QStringLiteral("下发后设备立即切换 telemetry 上报周期，允许 100~10000 ms"), periodBox);
    periodNote->setObjectName(QStringLiteral("hintLabel"));
    periodNote->setWordWrap(true);

    m_periodSpin = new QSpinBox(periodBox);
    m_periodSpin->setRange(100, 10000);
    m_periodSpin->setSingleStep(100);
    m_periodSpin->setValue(1000);
    m_periodSpin->setSuffix(QStringLiteral(" ms"));
    m_periodSpin->setMinimumHeight(28);
    m_periodSpin->setMinimumWidth(110);

    m_periodBtn = new QPushButton(QStringLiteral("下发周期"), periodBox);
    m_periodBtn->setMinimumHeight(30);
    m_periodBtn->setMinimumWidth(100);
    connect(m_periodBtn, &QPushButton::clicked, this, &DeviceControlPage::onSendPeriod);

    QHBoxLayout *periodRow = new QHBoxLayout;
    periodRow->setSpacing(8);
    periodRow->addWidget(m_periodSpin);
    periodRow->addWidget(m_periodBtn);
    periodRow->addStretch(1);

    QVBoxLayout *periodLayout = new QVBoxLayout(periodBox);
    periodLayout->setContentsMargins(10, 8, 10, 10);
    periodLayout->setSpacing(8);
    periodLayout->addWidget(periodNote);
    periodLayout->addLayout(periodRow);
    periodLayout->addStretch(1);

    QGroupBox *thresholdBox = new QGroupBox(QStringLiteral("告警阈值（set_threshold）"), this);
    QLabel *thresholdNote = new QLabel(
        QStringLiteral("温度 / 湿度 / CO₂ 上限；设备侧允许 温度 0~80 ℃、湿度 20~100 %、CO₂ 400~5000 ppm"),
        thresholdBox);
    thresholdNote->setObjectName(QStringLiteral("hintLabel"));
    thresholdNote->setWordWrap(true);

    auto makeValueSpin = [thresholdBox](double lo, double hi, double step, int decimals,
                                        double value, const QString &suffix) {
        QDoubleSpinBox *sp = new QDoubleSpinBox(thresholdBox);
        sp->setRange(lo, hi);
        sp->setSingleStep(step);
        sp->setDecimals(decimals);
        sp->setValue(value);
        sp->setSuffix(suffix);
        sp->setMinimumHeight(28);
        sp->setMinimumWidth(112);
        return sp;
    };
    m_tempHighSpin = makeValueSpin(0.0, 80.0, 0.1, 1, 35.0, QStringLiteral(" ℃"));
    m_humiHighSpin = makeValueSpin(20.0, 100.0, 0.5, 1, 80.0, QStringLiteral(" %"));
    m_co2HighSpin  = makeValueSpin(400.0, 5000.0, 10.0, 0, 1000.0, QStringLiteral(" ppm"));

    m_thresholdBtn = new QPushButton(QStringLiteral("下发阈值"), thresholdBox);
    m_thresholdBtn->setMinimumHeight(30);
    m_thresholdBtn->setMinimumWidth(100);
    connect(m_thresholdBtn, &QPushButton::clicked, this, &DeviceControlPage::onSendThreshold);

    QGridLayout *thGrid = new QGridLayout;
    thGrid->setHorizontalSpacing(6);
    thGrid->setVerticalSpacing(6);
    const QStringList labels = {QStringLiteral("温度上限"), QStringLiteral("湿度上限"),
                                QStringLiteral("CO₂ 上限")};
    QDoubleSpinBox *spins[] = {m_tempHighSpin, m_humiHighSpin, m_co2HighSpin};
    for (int i = 0; i < 3; ++i) {
        QLabel *l = new QLabel(labels.at(i), thresholdBox);
        l->setObjectName(QStringLiteral("filterLabel"));
        thGrid->addWidget(l, 0, i * 2);
        thGrid->addWidget(spins[i], 0, i * 2 + 1);
    }
    thGrid->setColumnStretch(6, 1);

    QHBoxLayout *thresholdRow = new QHBoxLayout;
    thresholdRow->setSpacing(8);
    thresholdRow->addWidget(thresholdNote, 1);
    thresholdRow->addWidget(m_thresholdBtn, 0, Qt::AlignBottom);

    QVBoxLayout *thresholdLayout = new QVBoxLayout(thresholdBox);
    thresholdLayout->setContentsMargins(10, 8, 10, 10);
    thresholdLayout->setSpacing(8);
    thresholdLayout->addLayout(thGrid);
    thresholdLayout->addLayout(thresholdRow);
    thresholdLayout->addStretch(1);

    QHBoxLayout *controlRow = new QHBoxLayout;
    controlRow->setContentsMargins(0, 0, 0, 0);
    controlRow->setSpacing(8);
    controlRow->addWidget(periodBox, 2);
    controlRow->addWidget(thresholdBox, 3);

    // ---- 最近一条命令的结果 ----
    QFrame *resultCard = new QFrame(this);
    resultCard->setObjectName(QStringLiteral("resultCard"));
    resultCard->setStyleSheet(QStringLiteral(
        "QFrame#resultCard { background: #f9fafb; border: 1px solid #e5e7eb; border-radius: 6px; }"));
    QLabel *resultTag = new QLabel(QStringLiteral("最近命令"), resultCard);
    resultTag->setObjectName(QStringLiteral("filterLabel"));
    m_resultLabel = new QLabel(
        QStringLiteral("尚未下发命令：在“实时监控”页选中一台在线设备，回到本页点“下发周期”或“下发阈值”"),
        resultCard);
    m_resultLabel->setObjectName(QStringLiteral("controlResult"));
    m_resultLabel->setWordWrap(true);
    m_resultLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_resultLabel->setStyleSheet(QStringLiteral("color: %1;").arg(QLatin1String(kColorGray)));
    QHBoxLayout *resultLayout = new QHBoxLayout(resultCard);
    resultLayout->setContentsMargins(10, 6, 10, 6);
    resultLayout->setSpacing(8);
    resultLayout->addWidget(resultTag);
    resultLayout->addWidget(m_resultLabel, 1);

    // ---- 命令记录表 ----
    QLabel *tableTitle = new QLabel(QStringLiteral("命令记录"), this);
    tableTitle->setStyleSheet(QStringLiteral("font-size: 14px; font-weight: 600;"));
    QLabel *tableHint = new QLabel(
        QStringLiteral("最新在上 · 最多 %1 条 · 悬停查看 cmd_id 与尝试次数 · 橙=等待 ack，绿=成功，红=失败/超时/未发送")
            .arg(CommandLogModel::kMaxRows),
        this);
    tableHint->setObjectName(QStringLiteral("hintLabel"));
    QHBoxLayout *tableHead = new QHBoxLayout;
    tableHead->setContentsMargins(0, 0, 0, 0);
    tableHead->addWidget(tableTitle);
    tableHead->addSpacing(12);
    tableHead->addWidget(tableHint);
    tableHead->addStretch(1);

    m_model = new CommandLogModel(this);
    m_table = new QTableView(this);
    m_table->setModel(m_model);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setSelectionMode(QAbstractItemView::SingleSelection);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->setAlternatingRowColors(true);
    m_table->setShowGrid(false);
    m_table->setWordWrap(false);
    m_table->setSortingEnabled(false); // 始终“最新在上”，不提供排序
    m_table->verticalHeader()->setVisible(false);
    m_table->verticalHeader()->setDefaultSectionSize(28);
    m_table->horizontalHeader()->setHighlightSections(false);
    m_table->horizontalHeader()->setStretchLastSection(true);
    m_table->setColumnWidth(CommandLogModel::ColTime, 104);
    m_table->setColumnWidth(CommandLogModel::ColDevice, 96);
    m_table->setColumnWidth(CommandLogModel::ColCommand, 120);
    m_table->setColumnWidth(CommandLogModel::ColParams, 330);
    m_table->setColumnWidth(CommandLogModel::ColStatus, 112);
    m_table->setColumnWidth(CommandLogModel::ColElapsed, 80);

    QVBoxLayout *root = new QVBoxLayout(this);
    root->setContentsMargins(10, 8, 10, 8);
    root->setSpacing(8);
    root->addLayout(titleRow);
    root->addWidget(targetBox);
    root->addLayout(controlRow);
    root->addWidget(resultCard);
    root->addLayout(tableHead);
    root->addWidget(m_table, 1);
}

QString DeviceControlPage::targetDeviceId() const
{
    return m_deviceCombo ? m_deviceCombo->currentData().toString() : QString();
}

void DeviceControlPage::setResult(const QString &text, const QString &color)
{
    m_resultLabel->setText(text);
    m_resultLabel->setStyleSheet(QStringLiteral("color: %1;").arg(color));
}

void DeviceControlPage::refreshDeviceHint()
{
    const QString id = targetDeviceId();
    if (id.isEmpty()) {
        m_deviceHint->setText(QStringLiteral("未选择设备"));
        m_deviceHint->setStyleSheet(QStringLiteral("color: %1;").arg(QLatin1String(kColorGray)));
        return;
    }
    const DeviceState st = m_devices.value(id);
    if (st.online) {
        m_deviceHint->setText(QStringLiteral("● 在线 · 对端 %1 · 固件 %2 · 传感器 %3")
                                  .arg(st.peer.isEmpty() ? QStringLiteral("—") : st.peer,
                                       st.fw.isEmpty() ? QStringLiteral("—") : st.fw,
                                       st.sensors.isEmpty() ? QStringLiteral("—")
                                                            : st.sensors.join(QLatin1Char(','))));
        m_deviceHint->setStyleSheet(QStringLiteral("color: %1;").arg(QLatin1String(kColorGreen)));
    } else {
        const QString reason = m_offlineReason.value(id);
        m_deviceHint->setText(QStringLiteral("○ 离线%1")
                                  .arg(reason.isEmpty() ? QString()
                                                        : QStringLiteral(" · ") + reason));
        m_deviceHint->setStyleSheet(QStringLiteral("color: %1;").arg(QLatin1String(kColorRed)));
    }
}

void DeviceControlPage::upsertDevice(const DeviceState &state)
{
    if (state.deviceId.isEmpty())
        return;
    m_devices.insert(state.deviceId, state);
    if (state.online)
        m_offlineReason.remove(state.deviceId);

    const QString text = QStringLiteral("%1（%2）")
                             .arg(state.deviceId,
                                  state.online ? QStringLiteral("在线") : QStringLiteral("离线"));
    const int idx = m_deviceCombo->findData(state.deviceId);
    if (idx < 0) {
        // 首次见到的设备：去掉占位项后追加
        if (m_deviceCombo->count() == 1 && m_deviceCombo->itemData(0).toString().isEmpty()) {
            QSignalBlocker blocker(m_deviceCombo);
            m_deviceCombo->clear();
        }
        QSignalBlocker blocker(m_deviceCombo);
        m_deviceCombo->addItem(text, state.deviceId);
        if (m_deviceCombo->currentIndex() < 0)
            m_deviceCombo->setCurrentIndex(0);
    } else {
        QSignalBlocker blocker(m_deviceCombo);
        m_deviceCombo->setItemText(idx, text);
    }
    refreshDeviceHint();
}

void DeviceControlPage::setDeviceOffline(const QString &deviceId, const QString &reason)
{
    if (deviceId.isEmpty())
        return;
    DeviceState st = m_devices.value(deviceId);
    st.deviceId = deviceId;
    st.online = false;
    m_devices.insert(deviceId, st);
    m_offlineReason.insert(deviceId, reason);

    const QString text = QStringLiteral("%1（离线）").arg(deviceId);
    const int idx = m_deviceCombo->findData(deviceId);
    if (idx < 0) {
        QSignalBlocker blocker(m_deviceCombo);
        if (m_deviceCombo->count() == 1 && m_deviceCombo->itemData(0).toString().isEmpty())
            m_deviceCombo->clear();
        m_deviceCombo->addItem(text, deviceId);
        if (m_deviceCombo->currentIndex() < 0)
            m_deviceCombo->setCurrentIndex(0);
    } else {
        QSignalBlocker blocker(m_deviceCombo);
        m_deviceCombo->setItemText(idx, text);
    }
    refreshDeviceHint();
    refreshResendButton();
}

void DeviceControlPage::selectDevice(const QString &deviceId)
{
    const int idx = m_deviceCombo->findData(deviceId);
    if (idx < 0)
        return;
    if (m_deviceCombo->currentIndex() != idx) {
        QSignalBlocker blocker(m_deviceCombo);
        m_deviceCombo->setCurrentIndex(idx);
    }
    refreshDeviceHint();
}

void DeviceControlPage::onDeviceChanged(int index)
{
    Q_UNUSED(index)
    refreshDeviceHint();
}

void DeviceControlPage::refreshResendButton()
{
    m_resendBtn->setEnabled(m_manager->canResend());
}

void DeviceControlPage::submit(const QString &name, const QJsonObject &params)
{
    QString err;
    const QString cmdId = m_manager->sendCommand(targetDeviceId(), name, params, &err);
    if (cmdId.isEmpty()) {
        const QString msg = QStringLiteral("未下发：%1").arg(err);
        setResult(msg, QLatin1String(kColorRed));
        emit notice(msg);
    }
    // 成功时 result 与表格由 commandQueued 信号更新，避免两处口径不一致
}

void DeviceControlPage::onSendPeriod()
{
    QJsonObject params;
    params.insert(QStringLiteral("ms"), m_periodSpin->value());
    submit(QStringLiteral("set_sample_period"), params);
}

void DeviceControlPage::onSendThreshold()
{
    QJsonObject params;
    params.insert(QStringLiteral("temp_high"), m_tempHighSpin->value());
    params.insert(QStringLiteral("humi_high"), m_humiHighSpin->value());
    params.insert(QStringLiteral("co2_high"), m_co2HighSpin->value());
    submit(QStringLiteral("set_threshold"), params);
}

void DeviceControlPage::onResend()
{
    QString err;
    const QString cmdId = m_manager->resendLast(&err);
    if (cmdId.isEmpty()) {
        const QString msg = QStringLiteral("未重发：%1").arg(err);
        setResult(msg, QLatin1String(kColorRed));
        emit notice(msg);
    }
}

void DeviceControlPage::onCommandQueued(const CommandRecord &rec)
{
    m_model->addRecord(rec);
    m_lastSubmittedCmdId = rec.cmdId;
    const QString params = CommandManager::formatParams(rec.name, rec.params);
    const QString text = QStringLiteral("已下发 [%1] %2 %3（%4）→ 等待 ack…%5")
                             .arg(rec.cmdId, rec.deviceId,
                                  CommandManager::commandTitle(rec.name), params,
                                  rec.attempt > 1
                                      ? QStringLiteral("（第 %1 次尝试）").arg(rec.attempt)
                                      : QString());
    setResult(text, QLatin1String(kColorAmber));
    refreshResendButton();
}

void DeviceControlPage::onCommandFinished(const CommandRecord &rec)
{
    m_model->updateRecord(rec);
    refreshResendButton();
    if (rec.cmdId != m_lastSubmittedCmdId)
        return;

    const qint64 elapsed = rec.finishedMs > rec.sentMs ? rec.finishedMs - rec.sentMs : 0;
    const QString title = CommandManager::commandTitle(rec.name);
    switch (rec.status) {
    case CommandStatus::Ok:
        setResult(QStringLiteral("✓ %1 %2 %3 执行成功 · %4 ms · %5")
                      .arg(rec.cmdId, rec.deviceId, title)
                      .arg(elapsed)
                      .arg(rec.message.isEmpty() ? QStringLiteral("设备已确认") : rec.message),
                  QLatin1String(kColorGreen));
        break;
    case CommandStatus::Error:
        setResult(QStringLiteral("✗ %1 %2 %3 执行失败 · %4 ms · code=%5 · %6")
                      .arg(rec.cmdId, rec.deviceId, title)
                      .arg(elapsed)
                      .arg(rec.code)
                      .arg(rec.message.isEmpty() ? QStringLiteral("设备返回 error")
                                                 : rec.message),
                  QLatin1String(kColorRed));
        break;
    case CommandStatus::Timeout:
        setResult(QStringLiteral("✗ %1 %2 %3 超时 · %4 ms · %5；可点“重试上次”重新下发")
                      .arg(rec.cmdId, rec.deviceId, title)
                      .arg(elapsed)
                      .arg(rec.message),
                  QLatin1String(kColorRed));
        break;
    case CommandStatus::Failed:
        setResult(QStringLiteral("✗ %1 %2 %3 未发送 · %4")
                      .arg(rec.cmdId, rec.deviceId, title, rec.message),
                  QLatin1String(kColorRed));
        break;
    case CommandStatus::Pending:
        break;
    }
}

void DeviceControlPage::onPendingChanged(int count)
{
    if (count > 0) {
        m_pendingLabel->setText(QStringLiteral("等待 ack：%1 条").arg(count));
        m_pendingLabel->setStyleSheet(QStringLiteral("color: %1;").arg(QLatin1String(kColorAmber)));
    } else {
        m_pendingLabel->setText(QStringLiteral("空闲"));
        m_pendingLabel->setStyleSheet(QStringLiteral("color: %1;").arg(QLatin1String(kColorGray)));
    }
    refreshResendButton();
}
