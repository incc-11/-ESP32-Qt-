#include "telemetrypanel.h"

#include <QComboBox>
#include <QDateTime>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QTimer>
#include <QVBoxLayout>

#include <cmath>

namespace {

// 无数据时的默认量程（保证空图也有合理刻度）
const double kDefaultLo[MetricCount] = { 15.0, 20.0, 0.0, 300.0 };
const double kDefaultHi[MetricCount] = { 40.0, 90.0, 1200.0, 1200.0 };

// 把 [minV, maxV] 撑开一点余量，并取整到 1/2/5×10^n 的"好读"刻度
void niceRange(double minV, double maxV, double &lo, double &hi)
{
    if (maxV < minV) {
        lo = 0.0;
        hi = 1.0;
        return;
    }
    const double span = maxV - minV;
    if (span < 1e-9) {
        const double d = qMax(0.5, qAbs(maxV) * 0.02);
        lo = minV - d;
        hi = maxV + d;
    } else {
        const double pad = span * 0.12;
        lo = minV - pad;
        hi = maxV + pad;
    }

    const double rawStep = (hi - lo) / 4.0;
    const double mag = std::pow(10.0, std::floor(std::log10(rawStep)));
    const double norm = rawStep / mag;
    double step;
    if (norm <= 1.0)
        step = 1.0;
    else if (norm <= 2.0)
        step = 2.0;
    else if (norm <= 5.0)
        step = 5.0;
    else
        step = 10.0;
    step *= mag;

    lo = std::floor(lo / step) * step;
    hi = std::ceil(hi / step) * step;
}

} // namespace

TelemetryPanel::TelemetryPanel(TelemetryStore *store, QWidget *parent)
    : QWidget(parent)
    , m_store(store)
{
    buildUi();
    updateHeader();

    m_timer = new QTimer(this);
    m_timer->setInterval(kRefreshIntervalMs);
    connect(m_timer, &QTimer::timeout, this, &TelemetryPanel::refresh);
    m_timer->start();
}

void TelemetryPanel::buildUi()
{
    QVBoxLayout *root = new QVBoxLayout(this);
    root->setContentsMargins(10, 8, 10, 8);
    root->setSpacing(8);

    // ---- 头部：标题 + 当前设备 + 在线状态 + 时间窗 + 暂停 ----
    QLabel *title = new QLabel(QStringLiteral("实时监控"), this);
    title->setStyleSheet(QStringLiteral("font-size: 14px; font-weight: 600;"));

    m_deviceLabel = new QLabel(this);
    m_stateLabel = new QLabel(this);

    QLabel *winLabel = new QLabel(QStringLiteral("时间窗"), this);
    winLabel->setStyleSheet(QStringLiteral("color: #6b7280;"));

    m_windowCombo = new QComboBox(this);
    m_windowCombo->addItem(QStringLiteral("1 分钟"), 1);
    m_windowCombo->addItem(QStringLiteral("5 分钟"), 5);
    m_windowCombo->addItem(QStringLiteral("10 分钟"), 10);
    m_windowCombo->setCurrentIndex(0);
    m_windowMin = 1;
    connect(m_windowCombo, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, &TelemetryPanel::onWindowChanged);

    m_pauseBtn = new QPushButton(QStringLiteral("暂停曲线"), this);
    m_pauseBtn->setCheckable(true);
    m_pauseBtn->setMinimumWidth(88);
    connect(m_pauseBtn, &QPushButton::toggled, this, &TelemetryPanel::onPauseToggled);

    QHBoxLayout *head = new QHBoxLayout;
    head->setContentsMargins(0, 0, 0, 0);
    head->setSpacing(10);
    head->addWidget(title);
    head->addWidget(m_deviceLabel);
    head->addWidget(m_stateLabel);
    head->addStretch(1);
    head->addWidget(winLabel);
    head->addWidget(m_windowCombo);
    head->addWidget(m_pauseBtn);
    root->addLayout(head);

    // ---- 4 张卡片在一行、4 张曲线在下一行，按列对齐（卡片正上方对应曲线） ----
    QGridLayout *grid = new QGridLayout;
    grid->setContentsMargins(0, 0, 0, 0);
    grid->setHorizontalSpacing(8);
    grid->setVerticalSpacing(8);

    for (int m = 0; m < MetricCount; ++m) {
        const QString color = metricColor(m);
        const QString name = metricName(m);

        // 卡片：左侧 4px 指标色条，大数字 + 单位 + 小字状态
        QFrame *card = new QFrame(this);
        card->setObjectName(QStringLiteral("metricCard"));
        card->setStyleSheet(
            QStringLiteral("QFrame#metricCard { background: #ffffff; border: 1px solid #e5e7eb;"
                           " border-left: 4px solid %1; border-radius: 6px; }"
                           "QLabel#metricName { color: #6b7280; font-size: 12px; }"
                           "QLabel#metricValue { color: #111827; font-size: 26px; font-weight: 700; }"
                           "QLabel#metricUnit { color: #6b7280; font-size: 12px; }"
                           "QLabel#metricRange { color: #6b7280; font-size: 11px; }")
                .arg(color));

        QLabel *nameLabel = new QLabel(name, card);
        nameLabel->setObjectName(QStringLiteral("metricName"));

        QLabel *valueLabel = new QLabel(QStringLiteral("—"), card);
        valueLabel->setObjectName(QStringLiteral("metricValue"));

        QLabel *unitLabel = new QLabel(metricUnit(m), card);
        unitLabel->setObjectName(QStringLiteral("metricUnit"));

        QLabel *rangeLabel = new QLabel(QStringLiteral("等待数据"), card);
        rangeLabel->setObjectName(QStringLiteral("metricRange"));

        QHBoxLayout *valueRow = new QHBoxLayout;
        valueRow->setContentsMargins(0, 0, 0, 0);
        valueRow->setSpacing(4);
        valueRow->addWidget(valueLabel);
        valueRow->addWidget(unitLabel, 0, Qt::AlignBottom);
        valueRow->addStretch(1);

        QVBoxLayout *cardLayout = new QVBoxLayout(card);
        cardLayout->setContentsMargins(12, 8, 12, 8);
        cardLayout->setSpacing(2);
        cardLayout->addWidget(nameLabel);
        cardLayout->addLayout(valueRow);
        cardLayout->addWidget(rangeLabel);

        // 曲线：一指标一图、一 Y 轴
        m_ui[m].valueLabel = valueLabel;
        m_ui[m].rangeLabel = rangeLabel;

        QLineSeries *series = new QLineSeries;
        QPen pen{QColor(color)};
        pen.setWidthF(1.6);
        series->setPen(pen);

        QChart *chart = new QChart;
        chart->addSeries(series);
        chart->legend()->hide();
        chart->setAnimationOptions(QChart::NoAnimation); // 200 ms 重绘，开动画只会更卡
        chart->setBackgroundBrush(QBrush(Qt::white));
        chart->setBackgroundPen(QPen(QColor(0xd1, 0xd5, 0xdb)));
        chart->setBackgroundRoundness(6.0);
        chart->setMargins(QMargins(8, 4, 10, 6));
        chart->setTitle(QStringLiteral("%1（%2）").arg(name, metricUnit(m)));
        QFont titleFont;
        titleFont.setPointSize(9);
        titleFont.setBold(true);
        chart->setTitleFont(titleFont);
        chart->setTitleBrush(QColor(0x37, 0x41, 0x51));

        QFont axisFont;
        axisFont.setPointSize(8);

        QDateTimeAxis *axisX = new QDateTimeAxis;
        axisX->setFormat(QStringLiteral("HH:mm:ss"));
        axisX->setTickCount(5);
        axisX->setLabelsFont(axisFont);
        axisX->setLabelsColor(QColor(0x6b, 0x72, 0x80));
        axisX->setGridLineColor(QColor(0xe5, 0xe7, 0xeb));
        axisX->setLinePenColor(QColor(0xd1, 0xd5, 0xdb));

        QValueAxis *axisY = new QValueAxis;
        axisY->setLabelFormat(metricDecimals(m) > 0 ? QStringLiteral("%.1f") : QStringLiteral("%.0f"));
        axisY->setTickCount(5);
        axisY->setLabelsFont(axisFont);
        axisY->setLabelsColor(QColor(0x6b, 0x72, 0x80));
        axisY->setGridLineColor(QColor(0xe5, 0xe7, 0xeb));
        axisY->setLinePenColor(QColor(0xd1, 0xd5, 0xdb));
        axisY->setRange(kDefaultLo[m], kDefaultHi[m]);

        chart->addAxis(axisX, Qt::AlignBottom);
        chart->addAxis(axisY, Qt::AlignLeft);
        series->attachAxis(axisX);
        series->attachAxis(axisY);

        QChartView *view = new QChartView(chart, this);
        view->setRenderHint(QPainter::Antialiasing);
        view->setFrameShape(QFrame::NoFrame);
        view->setBackgroundBrush(Qt::white);
        view->setMinimumHeight(170);
        view->setMinimumWidth(200);

        m_ui[m].series = series;
        m_ui[m].chart = chart;
        m_ui[m].view = view;
        m_ui[m].axisX = axisX;
        m_ui[m].axisY = axisY;

        grid->addWidget(card, 0, m);
        grid->addWidget(view, 1, m);
        grid->setColumnStretch(m, 1);
    }
    grid->setRowStretch(1, 1);
    root->addLayout(grid, 1);
}

void TelemetryPanel::updateHeader()
{
    if (m_deviceId.isEmpty()) {
        m_deviceLabel->setText(QStringLiteral("未选择设备"));
        m_deviceLabel->setStyleSheet(QStringLiteral("color: #374151; font-weight: 600;"));
        m_stateLabel->setText(QStringLiteral("请在下方设备表中选择设备"));
        m_stateLabel->setStyleSheet(QStringLiteral("color: #6b7280; font-size: 12px;"));
        return;
    }

    m_deviceLabel->setText(QStringLiteral("当前设备：%1").arg(m_deviceId));
    m_deviceLabel->setStyleSheet(QStringLiteral("color: #111827; font-weight: 600;"));

    if (m_online) {
        m_stateLabel->setText(QStringLiteral("● 在线"));
        m_stateLabel->setStyleSheet(QStringLiteral("color: #15803d; font-size: 12px;"));
    } else {
        m_stateLabel->setText(m_reason.isEmpty() ? QStringLiteral("○ 离线")
                                                 : QStringLiteral("○ 离线：%1").arg(m_reason));
        m_stateLabel->setStyleSheet(QStringLiteral("color: #b91c1c; font-size: 12px;"));
    }
}

void TelemetryPanel::setDevice(const QString &deviceId, bool online, const QString &offlineReason)
{
    if (deviceId == m_deviceId) {
        setDeviceOnline(deviceId, online, offlineReason);
        return;
    }

    m_deviceId = deviceId;
    m_online = online;
    m_reason = offlineReason;

    // 切换设备时恢复刷新（暂停是"看当前设备"的操作，换设备后继续追新数据）
    if (m_pauseBtn->isChecked())
        m_pauseBtn->setChecked(false);

    resetCharts();
    updateHeader();
    refresh(); // 立即重绘一次，不等下一个 200 ms
}

void TelemetryPanel::setDeviceOnline(const QString &deviceId, bool online, const QString &offlineReason)
{
    if (deviceId != m_deviceId)
        return; // 别的设备上下线，与本面板无关
    m_online = online;
    m_reason = offlineReason;
    updateHeader();
}

void TelemetryPanel::onPauseToggled(bool paused)
{
    m_paused = paused;
    m_pauseBtn->setText(paused ? QStringLiteral("继续曲线") : QStringLiteral("暂停曲线"));
    if (paused) {
        m_pausedAtMs = QDateTime::currentMSecsSinceEpoch(); // 停在暂停时刻，坐标轴不再前进
    } else {
        refresh();
    }
}

void TelemetryPanel::onWindowChanged(int index)
{
    const int minutes = m_windowCombo->itemData(index).toInt();
    if (minutes <= 0 || minutes == m_windowMin)
        return;
    m_windowMin = minutes;
    m_paused = false;
    if (m_pauseBtn->isChecked())
        m_pauseBtn->setChecked(false);
    resetCharts();
    refresh();
}

void TelemetryPanel::resetCharts()
{
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    const qint64 tStart = now - qint64(m_windowMin) * 60000;

    for (int m = 0; m < MetricCount; ++m) {
        MetricUi &ui = m_ui[m];
        ui.series->clear();
        ui.axisX->setFormat(m_windowMin <= 1 ? QStringLiteral("HH:mm:ss") : QStringLiteral("HH:mm"));
        ui.axisX->setRange(QDateTime::fromMSecsSinceEpoch(tStart), QDateTime::fromMSecsSinceEpoch(now));
        ui.axisY->setRange(kDefaultLo[m], kDefaultHi[m]);
        ui.valueLabel->setText(QStringLiteral("—"));
        ui.rangeLabel->setText(QStringLiteral("等待数据"));
    }
}

void TelemetryPanel::refresh()
{
    if (m_paused || m_deviceId.isEmpty())
        return;

    const qint64 tEnd = QDateTime::currentMSecsSinceEpoch();
    const qint64 tStart = tEnd - qint64(m_windowMin) * 60000;

    const QVector<TelemetrySample> win = m_store->samplesSince(m_deviceId, tStart);
    TelemetrySample latest;
    const bool hasLatest = m_store->latest(m_deviceId, &latest);

    for (int m = 0; m < MetricCount; ++m)
        updateMetricUi(m, hasLatest ? &latest : nullptr, win, tStart, tEnd);
}

void TelemetryPanel::updateMetricUi(int metric, const TelemetrySample *latest,
                                    const QVector<TelemetrySample> &winSamples,
                                    qint64 tStart, qint64 tEnd)
{
    MetricUi &ui = m_ui[metric];
    const int dec = metricDecimals(metric);

    // ---- 曲线点：只取该路有效的采样，缺失不补 0 ----
    QVector<QPointF> pts;
    pts.reserve(winSamples.size());
    double lo = 0.0;
    double hi = 0.0;
    bool any = false;
    for (const TelemetrySample &s : winSamples) {
        if (!s.valid[metric])
            continue;
        const double v = s.value[metric];
        pts.append(QPointF(static_cast<double>(s.tMs), v));
        if (!any) {
            lo = hi = v;
            any = true;
        } else {
            lo = qMin(lo, v);
            hi = qMax(hi, v);
        }
    }
    ui.series->replace(pts);

    // ---- 坐标轴：X 固定为时间窗（窗口滑动），Y 自适应但取整到好读刻度 ----
    ui.axisX->setRange(QDateTime::fromMSecsSinceEpoch(tStart), QDateTime::fromMSecsSinceEpoch(tEnd));
    double yLo = kDefaultLo[metric];
    double yHi = kDefaultHi[metric];
    if (any)
        niceRange(lo, hi, yLo, yHi);
    ui.axisY->setRange(yLo, yHi);

    // ---- 卡片：大数字取最新采样（不受时间窗影响），小字给更新时间与窗口内范围 ----
    if (latest && latest->valid[metric]) {
        ui.valueLabel->setText(QString::number(latest->value[metric], 'f', dec));

        const QString when = QDateTime::fromMSecsSinceEpoch(latest->tMs)
                                 .toString(QStringLiteral("HH:mm:ss"));
        if (any) {
            ui.rangeLabel->setText(QStringLiteral("更新 %1 · %2~%3")
                                       .arg(when,
                                            QString::number(lo, 'f', dec),
                                            QString::number(hi, 'f', dec)));
        } else {
            ui.rangeLabel->setText(QStringLiteral("更新 %1 · 窗口内无数据").arg(when));
        }
    } else {
        ui.valueLabel->setText(QStringLiteral("—"));
        ui.rangeLabel->setText(QStringLiteral("等待数据"));
    }
}
