#ifndef ALARMCENTERPAGE_H
#define ALARMCENTERPAGE_H

#include <QWidget>

#include "core/types.h"

class QComboBox;
class QLabel;
class QPushButton;
class QTableView;
class AlarmFilterProxyModel;
class AlarmManager;
class AlarmTableModel;

// 告警中心页（步骤8）：
//   顶部计数（活动 / 未确认 / 已恢复 / 累计）+ 筛选（视图 / 设备 / 级别）+ 当前生效阈值提示
//   表格：告警生命周期与峰值，最新在前；选中未确认的活动告警可“确认选中”，或“全部确认”
//   数据由 AlarmManager 直接驱动（alarmTriggered/alarmUpdated/countsChanged/historyLoaded）
class AlarmCenterPage : public QWidget
{
    Q_OBJECT
public:
    explicit AlarmCenterPage(AlarmManager *manager, QWidget *parent = nullptr);

private slots:
    void onAlarmTriggered(const AlarmRecord &rec);
    void onAlarmUpdated(const AlarmRecord &rec);
    void onCountsChanged(int active, int unacked, int cleared);
    void onHistoryLoaded(int total, int closedStale);
    void onThresholdsChanged(const QString &deviceId);
    void onSelectionChanged();
    void onAckSelected();
    void onAckAll();
    void onFilterChanged();

private:
    void buildUi();
    void refreshCounters();
    void refreshThresholdHint();
    void refreshDeviceFilter();
    void updateAckButton();
    QString currentAlarmId() const;

    AlarmManager *m_manager = nullptr;
    AlarmTableModel *m_model = nullptr;
    AlarmFilterProxyModel *m_proxy = nullptr;
    QTableView *m_table = nullptr;
    QComboBox *m_modeCombo = nullptr;
    QComboBox *m_deviceCombo = nullptr;
    QComboBox *m_severityCombo = nullptr;
    QPushButton *m_ackBtn = nullptr;
    QPushButton *m_ackAllBtn = nullptr;
    QLabel *m_activePill = nullptr;
    QLabel *m_unackedPill = nullptr;
    QLabel *m_clearedPill = nullptr;
    QLabel *m_totalLabel = nullptr;
    QLabel *m_thresholdLabel = nullptr;
};

#endif // ALARMCENTERPAGE_H
