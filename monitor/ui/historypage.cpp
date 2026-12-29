#include "historypage.h"

#include "core/storage.h"
#include "model/historytablemodel.h"

#include <QComboBox>
#include <QCoreApplication>
#include <QDateTime>
#include <QDateTimeEdit>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFontMetrics>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLocale>
#include <QPushButton>
#include <QTableView>
#include <QTextStream>
#include <QTime>
#include <QTimer>
#include <QVBoxLayout>

namespace {

QString formatCount(qint64 n)
{
    return QLocale(QLocale::Chinese).toString(static_cast<qlonglong>(n));
}

// CSV 字段转义：含逗号/引号/换行时用双引号包起来，内部引号翻倍
QString csvEscape(const QString &s)
{
    const bool needQuote = s.contains(QLatin1Char(',')) || s.contains(QLatin1Char('"'))
                           || s.contains(QLatin1Char('\n')) || s.contains(QLatin1Char('\r'));
    if (!needQuote)
        return s;
    QString t = s;
    t.replace(QLatin1Char('"'), QStringLiteral("\"\""));
    return QLatin1Char('"') + t + QLatin1Char('"');
}

} // namespace

HistoryPage::HistoryPage(Storage *storage, QWidget *parent)
    : QWidget(parent)
    , m_storage(storage)
{
    buildUi();

    connect(m_storage, &Storage::historyReady, this, &HistoryPage::onHistoryReady);
    connect(m_storage, &Storage::devicesChanged, this, &HistoryPage::setDevices);
}

void HistoryPage::buildUi()
{
    QLabel *title = new QLabel(QStringLiteral("历史数据"), this);
    title->setStyleSheet(QStringLiteral("font-size: 14px; font-weight: 600;"));
    QLabel *hint = new QLabel(
        QStringLiteral("数据来自 SQLite（每 500 ms 合批落库）· 最新在前 · 单次最多显示 5000 条 · 悬停单元格看原始 payload"),
        this);
    hint->setObjectName(QStringLiteral("hintLabel"));

    m_statusLabel = new QLabel(QStringLiteral("数据库未就绪"), this);
    m_statusLabel->setObjectName(QStringLiteral("historyStatus"));

    QHBoxLayout *titleRow = new QHBoxLayout;
    titleRow->setContentsMargins(0, 0, 0, 0);
    titleRow->addWidget(title);
    titleRow->addSpacing(12);
    titleRow->addWidget(hint);
    titleRow->addStretch(1);
    titleRow->addWidget(m_statusLabel);

    // ---- 筛选条 ----
    m_deviceCombo = new QComboBox(this);
    m_deviceCombo->setMinimumWidth(140);
    m_deviceCombo->addItem(QStringLiteral("全部设备"), QString());

    m_presetCombo = new QComboBox(this);
    m_presetCombo->addItems(QStringList()
                            << QStringLiteral("最近 5 分钟")
                            << QStringLiteral("最近 15 分钟")
                            << QStringLiteral("最近 1 小时")
                            << QStringLiteral("最近 24 小时")
                            << QStringLiteral("全部")
                            << QStringLiteral("自定义"));
    m_presetCombo->setCurrentIndex(Preset15Min);

    m_fromEdit = new QDateTimeEdit(this);
    m_fromEdit->setDisplayFormat(QStringLiteral("yyyy-MM-dd HH:mm:ss"));
    m_fromEdit->setCalendarPopup(true);
    m_fromEdit->setMinimumWidth(168);

    m_toEdit = new QDateTimeEdit(this);
    m_toEdit->setDisplayFormat(QStringLiteral("yyyy-MM-dd HH:mm:ss"));
    m_toEdit->setCalendarPopup(true);
    m_toEdit->setMinimumWidth(168);

    m_queryBtn = new QPushButton(QStringLiteral("查询"), this);
    m_queryBtn->setEnabled(false);
    m_queryBtn->setMinimumHeight(28);
    m_exportBtn = new QPushButton(QStringLiteral("导出 CSV"), this);
    m_exportBtn->setEnabled(false);
    m_exportBtn->setMinimumHeight(28);
    m_deviceCombo->setMinimumHeight(28);
    m_presetCombo->setMinimumHeight(28);
    m_fromEdit->setMinimumHeight(28);
    m_toEdit->setMinimumHeight(28);

    QLabel *deviceLabel = new QLabel(QStringLiteral("设备"), this);
    QLabel *timeLabel = new QLabel(QStringLiteral("时间"), this);
    QLabel *sepLabel = new QLabel(QStringLiteral("至"), this);
    deviceLabel->setObjectName(QStringLiteral("filterLabel"));
    timeLabel->setObjectName(QStringLiteral("filterLabel"));
    sepLabel->setObjectName(QStringLiteral("filterLabel"));

    QHBoxLayout *filterRow = new QHBoxLayout;
    filterRow->setContentsMargins(0, 0, 0, 0);
    filterRow->setSpacing(8);
    filterRow->addWidget(deviceLabel);
    filterRow->addWidget(m_deviceCombo);
    filterRow->addSpacing(8);
    filterRow->addWidget(timeLabel);
    filterRow->addWidget(m_presetCombo);
    filterRow->addWidget(m_fromEdit);
    filterRow->addWidget(sepLabel);
    filterRow->addWidget(m_toEdit);
    filterRow->addSpacing(4);
    filterRow->addWidget(m_queryBtn);
    filterRow->addWidget(m_exportBtn);
    filterRow->addStretch(1);

    // ---- 结果表 ----
    m_model = new HistoryTableModel(this);
    m_table = new QTableView(this);
    m_table->setModel(m_model);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setSelectionMode(QAbstractItemView::SingleSelection);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->setAlternatingRowColors(true);
    m_table->setShowGrid(false);
    m_table->setWordWrap(false);
    m_table->setSortingEnabled(false); // 结果已按 接收时间 降序，表头不提供排序
    m_table->verticalHeader()->setVisible(false);
    m_table->verticalHeader()->setDefaultSectionSize(28);
    m_table->horizontalHeader()->setHighlightSections(false);
    // 8 列等宽铺满整行：时间/数值列不会因为最后一列被拉长而显得空荡
    m_table->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    m_table->horizontalHeader()->setMinimumSectionSize(60);

    m_dbInfoLabel = new QLabel(this);
    m_dbInfoLabel->setObjectName(QStringLiteral("dbInfoLabel"));
    m_dbInfoLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);

    QVBoxLayout *root = new QVBoxLayout(this);
    root->setContentsMargins(10, 8, 10, 8);
    root->setSpacing(6);
    root->addLayout(titleRow);
    root->addLayout(filterRow);
    root->addWidget(m_table, 1);
    root->addWidget(m_dbInfoLabel);

    // ---- 信号 ----
    m_debounce = new QTimer(this);
    m_debounce->setSingleShot(true);
    m_debounce->setInterval(300);
    connect(m_debounce, &QTimer::timeout, this, &HistoryPage::runQuery);

    connect(m_presetCombo, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, &HistoryPage::onPresetChanged);
    connect(m_deviceCombo, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, &HistoryPage::onFilterChanged);
    connect(m_fromEdit, &QDateTimeEdit::dateTimeChanged, this, &HistoryPage::onTimeEdited);
    connect(m_toEdit, &QDateTimeEdit::dateTimeChanged, this, &HistoryPage::onTimeEdited);
    connect(m_queryBtn, &QPushButton::clicked, this, &HistoryPage::onQueryClicked);
    connect(m_exportBtn, &QPushButton::clicked, this, &HistoryPage::onExportClicked);

    // 预设只做初始时间，不触发查询（等 setDbReady + refreshNow）
    m_updating = true;
    syncTimeEditsToPreset();
    m_updating = false;
}

void HistoryPage::syncTimeEditsToPreset()
{
    const int idx = m_presetCombo->currentIndex();
    if (idx == PresetCustom)
        return;

    const QDateTime now = QDateTime::currentDateTime();
    QDateTime from;
    switch (idx) {
    case Preset5Min:
        from = now.addSecs(-5 * 60);
        break;
    case Preset15Min:
        from = now.addSecs(-15 * 60);
        break;
    case Preset1Hour:
        from = now.addSecs(-60 * 60);
        break;
    case Preset24Hour:
        from = now.addSecs(-24 * 60 * 60);
        break;
    case PresetAll:
    default:
        from = QDateTime(QDate(2000, 1, 1), QTime(0, 0, 0));
        break;
    }

    const bool old = m_updating;
    m_updating = true;
    m_fromEdit->setDateTime(from);
    m_toEdit->setDateTime(now);
    m_updating = old;
}

void HistoryPage::setStatus(const QString &text)
{
    m_statusLabel->setText(text);
}

void HistoryPage::scheduleQuery()
{
    if (!m_dbReady)
        return;
    m_debounce->start();
}

void HistoryPage::runQuery()
{
    m_debounce->stop();
    if (!m_dbReady) {
        setStatus(QStringLiteral("数据库未就绪，无法查询"));
        return;
    }
    const QDateTime from = m_fromEdit->dateTime();
    const QDateTime to = m_toEdit->dateTime();
    if (from > to) {
        setStatus(QStringLiteral("开始时间晚于结束时间"));
        return;
    }

    const QString deviceId = m_deviceCombo->currentData().toString();
    m_lastRequestId = m_storage->queryHistory(deviceId, from.toMSecsSinceEpoch(),
                                              to.toMSecsSinceEpoch(), Storage::kDefaultLimit);
    m_queryBtn->setEnabled(false);
    setStatus(QStringLiteral("查询中…"));
}

void HistoryPage::refreshNow()
{
    if (!m_dbReady)
        return;
    if (m_presetCombo->currentIndex() != PresetCustom)
        syncTimeEditsToPreset();
    runQuery();
}

void HistoryPage::onPresetChanged(int index)
{
    if (m_updating)
        return;
    if (index == PresetCustom)
        return; // 自定义：保留用户当前编辑的起止时间
    syncTimeEditsToPreset();
    scheduleQuery();
}

void HistoryPage::onTimeEdited()
{
    if (m_updating)
        return;
    if (m_presetCombo->currentIndex() != PresetCustom) {
        const bool old = m_updating;
        m_updating = true;
        m_presetCombo->setCurrentIndex(PresetCustom);
        m_updating = old;
    }
    scheduleQuery();
}

void HistoryPage::onFilterChanged()
{
    if (m_updating)
        return;
    scheduleQuery();
}

void HistoryPage::onQueryClicked()
{
    if (!m_dbReady)
        return;
    if (m_presetCombo->currentIndex() != PresetCustom)
        syncTimeEditsToPreset(); // 相对时间：点查询时以"现在"为右端点重算
    runQuery();
}

void HistoryPage::onHistoryReady(quint64 requestId, const QVector<TelemetryRow> &rows,
                                 qint64 matched, bool truncated)
{
    if (requestId != m_lastRequestId)
        return; // 用户又改了筛选条件，这是过期结果

    m_queryBtn->setEnabled(m_dbReady);
    m_model->setRows(rows);
    m_exportBtn->setEnabled(!rows.isEmpty());

    const QString ts = QTime::currentTime().toString(QStringLiteral("HH:mm:ss"));
    if (matched == 0) {
        setStatus(QStringLiteral("没有符合条件的记录 · %1").arg(ts));
    } else if (truncated) {
        setStatus(QStringLiteral("匹配 %1 条 · 仅显示最新 %2 条 · %3")
                      .arg(formatCount(matched), formatCount(rows.size()), ts));
    } else {
        setStatus(QStringLiteral("共 %1 条 · %2").arg(formatCount(matched), ts));
    }
}

void HistoryPage::setDevices(const QStringList &devices)
{
    const QString keep = m_deviceCombo->currentData().toString();
    const bool old = m_updating;
    m_updating = true;
    m_deviceCombo->clear();
    m_deviceCombo->addItem(QStringLiteral("全部设备"), QString());
    for (const QString &d : devices)
        m_deviceCombo->addItem(d, d);
    int idx = 0;
    if (!keep.isEmpty()) {
        idx = m_deviceCombo->findData(keep);
        if (idx < 0)
            idx = 0;
    }
    m_deviceCombo->setCurrentIndex(idx);
    m_updating = old;
}

void HistoryPage::setDbReady(bool ready, const QString &error)
{
    m_dbReady = ready;
    m_queryBtn->setEnabled(ready);
    if (!ready) {
        m_exportBtn->setEnabled(false);
        m_model->clear();
        setStatus(QStringLiteral("SQLite 不可用：%1").arg(error));
    } else {
        setStatus(QStringLiteral("已连接 SQLite"));
    }
}

void HistoryPage::setDbInfo(const QString &path, qint64 totalRows)
{
    m_dbPath = path;
    m_dbTotal = totalRows;
    const QString full = QStringLiteral("SQLite：%1 ｜ 已入库 %2 条")
                             .arg(QDir::toNativeSeparators(path), formatCount(totalRows));
    m_dbInfoLabel->setToolTip(full);
    const QFontMetrics fm(m_dbInfoLabel->font());
    m_dbInfoLabel->setText(fm.elidedText(full, Qt::ElideMiddle, 900));
}

bool HistoryPage::exportToFile(const QString &path, QString *error, int *exportedRows) const
{
    const QVector<TelemetryRow> &rows = m_model->rows();
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        if (error)
            *error = f.errorString();
        return false;
    }

    QTextStream ts(&f);
    ts.setCodec("UTF-8");
    ts.setGenerateByteOrderMark(true); // Excel 只有看到 BOM 才会按 UTF-8 解码中文表头

    ts << QStringLiteral("接收时间,设备时间,设备,序号,温度 (℃),湿度 (%),光照 (lx),CO₂ (ppm),原始 payload\r\n");

    for (const TelemetryRow &r : rows) {
        const QString recv = QDateTime::fromMSecsSinceEpoch(r.recvMs)
                                 .toString(QStringLiteral("yyyy-MM-dd HH:mm:ss.zzz"));
        const QString devTime = (r.devTsSec > 0)
                                    ? QDateTime::fromSecsSinceEpoch(r.devTsSec)
                                          .toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"))
                                    : QString();
        QStringList cols;
        cols << recv << devTime << csvEscape(r.deviceId) << QString::number(r.seq);
        for (int field = 0; field < FieldCount; ++field)
            cols << HistoryTableModel::metricText(r, field); // 缺失指标留空
        cols << csvEscape(r.payload);
        ts << cols.join(QLatin1Char(',')) << QStringLiteral("\r\n");
    }
    ts.flush();
    f.close();
    if (f.error() != QFileDevice::NoError) {
        if (error)
            *error = f.errorString();
        return false;
    }
    if (exportedRows)
        *exportedRows = rows.size();
    return true;
}

void HistoryPage::onExportClicked()
{
    if (m_model->rowCount() == 0) {
        setStatus(QStringLiteral("没有可导出的数据，请先查询"));
        return;
    }

    // 默认放到 <exe目录>/data/exports，文件名为 telemetry_yyyyMMdd_HHmmss.csv
    const QString dirPath = QCoreApplication::applicationDirPath() + QStringLiteral("/data/exports");
    QDir().mkpath(dirPath);
    const QString suggested = dirPath + QStringLiteral("/telemetry_%1.csv")
                                             .arg(QDateTime::currentDateTime()
                                                      .toString(QStringLiteral("yyyyMMdd_HHmmss")));

    QString path = QFileDialog::getSaveFileName(
        this, QStringLiteral("导出历史数据（CSV，UTF-8 带 BOM）"), suggested,
        QStringLiteral("CSV 文件 (*.csv)"));
    if (path.isEmpty()) {
        setStatus(QStringLiteral("已取消导出"));
        return;
    }
    if (!path.endsWith(QStringLiteral(".csv"), Qt::CaseInsensitive))
        path += QStringLiteral(".csv");

    QString err;
    int exported = 0;
    if (!exportToFile(path, &err, &exported)) {
        setStatus(QStringLiteral("导出失败：%1").arg(err));
        emit exportFinished(false, path, err);
        return;
    }

    setStatus(QStringLiteral("已导出 %1 条 → %2").arg(formatCount(exported), QFileInfo(path).fileName()));
    emit exportFinished(true, path, QString());
}
