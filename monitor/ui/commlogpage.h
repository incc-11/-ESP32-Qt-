#ifndef COMMLOGPAGE_H
#define COMMLOGPAGE_H

#include <QVector>
#include <QWidget>

#include "core/types.h"

class QComboBox;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;
class QShowEvent;
class QSortFilterProxyModel;
class QTableView;
class QTimer;
class LogFilterProxyModel;
class LogTableModel;
class QualityStats;
class QualityTableModel;

// 通信日志页（步骤9）：
//   上：6 张 KPI 卡片（接收帧/发送帧/非法帧/序号完整率/命令时延/在线设备）+ 设备通信质量表（14 列，可排序）
//   下：报文日志（方向/级别/设备/关键字筛选、暂停缓冲、清空、导出筛选结果 CSV）+ 选中行的报文详情
//   数据来源：MainWindow 每产生一条结构化日志调用 appendEntry；质量数字由 QualityStats（主线程）按口径累计，
//   页面自身 1 s 定时刷新卡片与质量表（不依赖信号风暴）。
class CommLogPage : public QWidget
{
    Q_OBJECT
public:
    static const int kMaxPending = 5000; // 暂停期间最多缓冲的日志条数

    explicit CommLogPage(QualityStats *stats, QWidget *parent = nullptr);

    int logCount() const;      // 模型内日志总条数
    int pendingCount() const;  // 暂停期间待显示条数
    bool isPaused() const { return m_paused; }

public slots:
    // 必在主线程调用（Metatype 直接拷贝）；暂停时进入缓冲，继续时整批补入表格
    void appendEntry(const LogEntry &entry);
    void clearLog();

signals:
    // 导出结果等需要写入主日志的通知（MainWindow 以 [export] 记录）
    void notice(const QString &text);

protected:
    // 页签切换回来时，如果之前视图贴底则重新滚到最新一条（隐藏期间滚动条范围不更新）
    void showEvent(QShowEvent *event) override;

private slots:
    void onTick();
    void onFilterChanged();
    void onTogglePause(bool paused);
    void onClearClicked();
    void onExportClicked();
    void onResetStats();
    void onSelectionChanged();

private:
    struct Card {
        QLabel *value = nullptr;
        QLabel *sub = nullptr;
    };

    void buildUi();
    QWidget *buildKpiRow();
    QWidget *buildQualityPanel();
    QWidget *buildLogPanel();
    QWidget *buildDetailPanel();

    void refreshQuality();
    void refreshKpi();
    void refreshDeviceFilter();
    void refreshCounters();
    void refreshDetail();
    void setCard(int index, const QString &value, const QString &sub,
                 const QString &valueColor = QString());
    void flushPending();
    void clearDetail();

    QualityStats *m_stats = nullptr;

    // 模型
    LogTableModel *m_model = nullptr;
    LogFilterProxyModel *m_proxy = nullptr;
    QualityTableModel *m_qualityModel = nullptr;
    QSortFilterProxyModel *m_qualityProxy = nullptr;

    // 上部
    QVector<Card> m_cards;
    QTableView *m_qualityTable = nullptr;
    QPushButton *m_resetBtn = nullptr;

    // 下部
    QTableView *m_logTable = nullptr;
    QComboBox *m_dirCombo = nullptr;
    QComboBox *m_levelCombo = nullptr;
    QComboBox *m_deviceCombo = nullptr;
    QLineEdit *m_search = nullptr;
    QPushButton *m_pauseBtn = nullptr;
    QPushButton *m_clearBtn = nullptr;
    QPushButton *m_exportBtn = nullptr;
    QLabel *m_pendingLabel = nullptr;
    QLabel *m_logCountLabel = nullptr;
    QLabel *m_qualityCountLabel = nullptr;
    QLabel *m_detailMeta = nullptr;
    QPlainTextEdit *m_detailRaw = nullptr;
    QTimer *m_timer = nullptr;

    QVector<LogEntry> m_pending;
    bool m_paused = false;
    bool m_followTail = true; // 视图是否贴底自动跟随（用户向上翻看历史时为 false，滚回底部恢复）
};

#endif // COMMLOGPAGE_H
