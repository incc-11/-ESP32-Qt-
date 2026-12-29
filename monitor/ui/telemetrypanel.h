#ifndef TELEMETRYPANEL_H
#define TELEMETRYPANEL_H

#include <QWidget>

#include <QtCharts/QChart>
#include <QtCharts/QChartView>
#include <QtCharts/QDateTimeAxis>
#include <QtCharts/QLineSeries>
#include <QtCharts/QValueAxis>

#include "core/telemetrystore.h"

QT_CHARTS_USE_NAMESPACE

class QComboBox;
class QLabel;
class QPushButton;
class QTimer;

// 实时监控面板：4 个数值卡片 + 4 张 QChart 曲线（一指标一图，避免量程不同挤在一根 Y 轴）
//   - 数据来自 TelemetryStore，由 200 ms 定时器节流刷新（不是每条遥测都重绘）
//   - 只显示"当前选中设备"的数据；切换设备时清空曲线并立即重绘
//   - 时间窗 1 / 5 / 10 分钟；暂停时冻结坐标轴与曲线，但后台继续收数
class TelemetryPanel : public QWidget
{
    Q_OBJECT
public:
    explicit TelemetryPanel(TelemetryStore *store, QWidget *parent = nullptr);

    QString deviceId() const { return m_deviceId; }

public slots:
    // 切换当前设备（清空旧曲线，立即刷新一次）
    void setDevice(const QString &deviceId, bool online, const QString &offlineReason = QString());
    // 仅更新在线状态（离线时保留最后一次曲线，只改头部状态文字）
    void setDeviceOnline(const QString &deviceId, bool online, const QString &offlineReason = QString());

private slots:
    void refresh();
    void onPauseToggled(bool paused);
    void onWindowChanged(int index);

private:
    struct MetricUi {
        QLabel *valueLabel = nullptr;   // 卡片大数字
        QLabel *rangeLabel = nullptr;   // 卡片小字：更新时间 + 窗口内范围
        QLineSeries *series = nullptr;
        QChart *chart = nullptr;
        QChartView *view = nullptr;
        QDateTimeAxis *axisX = nullptr;
        QValueAxis *axisY = nullptr;
    };

    void buildUi();
    void updateHeader();
    void resetCharts();
    void updateMetricUi(int metric, const TelemetrySample *latest,
                        const QVector<TelemetrySample> &winSamples,
                        qint64 tStart, qint64 tEnd);

    static const int kRefreshIntervalMs = 200;

    TelemetryStore *m_store = nullptr;
    MetricUi m_ui[MetricCount];
    QLabel *m_deviceLabel = nullptr;
    QLabel *m_stateLabel = nullptr;
    QComboBox *m_windowCombo = nullptr;
    QPushButton *m_pauseBtn = nullptr;
    QTimer *m_timer = nullptr;

    QString m_deviceId;
    bool m_online = false;
    QString m_reason;
    bool m_paused = false;
    int m_windowMin = 1;
    qint64 m_pausedAtMs = 0;
};

#endif // TELEMETRYPANEL_H
