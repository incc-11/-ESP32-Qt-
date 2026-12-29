#ifndef DEVICECONTROLPAGE_H
#define DEVICECONTROLPAGE_H

#include <QHash>
#include <QWidget>

#include "core/types.h"

class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QPushButton;
class QSpinBox;
class QTableView;
class CommandLogModel;
class CommandManager;

// 设备控制页（步骤7）：
//   选择目标设备（跟随“实时监控”页设备表的选中行）-> 下发采样周期 / 告警阈值
//   命令经 CommandManager 登记 cmd_id 与 3 s 超时；下方命令记录表实时显示 等待/成功/失败/超时/未发送
class DeviceControlPage : public QWidget
{
    Q_OBJECT
public:
    explicit DeviceControlPage(CommandManager *manager, QWidget *parent = nullptr);

    // 由主窗口根据网络线程事件同步设备状态
    void upsertDevice(const DeviceState &state);
    void setDeviceOffline(const QString &deviceId, const QString &reason);
    void selectDevice(const QString &deviceId);

signals:
    // 参数校验失败 / 设备离线 / 发送被拒 等需要写进主日志的提示
    void notice(const QString &text);

private slots:
    void onDeviceChanged(int index);
    void onSendPeriod();
    void onSendThreshold();
    void onResend();
    void onCommandQueued(const CommandRecord &rec);
    void onCommandFinished(const CommandRecord &rec);
    void onPendingChanged(int count);

private:
    void buildUi();
    void submit(const QString &name, const QJsonObject &params);
    void refreshDeviceHint();
    void refreshResendButton();
    void setResult(const QString &text, const QString &color);
    QString targetDeviceId() const;

    CommandManager *m_manager = nullptr;
    QHash<QString, DeviceState> m_devices;
    QHash<QString, QString> m_offlineReason;
    QString m_lastSubmittedCmdId;

    QComboBox *m_deviceCombo = nullptr;
    QLabel *m_deviceHint = nullptr;
    QSpinBox *m_periodSpin = nullptr;
    QDoubleSpinBox *m_tempHighSpin = nullptr;
    QDoubleSpinBox *m_humiHighSpin = nullptr;
    QDoubleSpinBox *m_co2HighSpin = nullptr;
    QPushButton *m_periodBtn = nullptr;
    QPushButton *m_thresholdBtn = nullptr;
    QPushButton *m_resendBtn = nullptr;
    QLabel *m_pendingLabel = nullptr;
    QLabel *m_resultLabel = nullptr;
    QTableView *m_table = nullptr;
    CommandLogModel *m_model = nullptr;
};

#endif // DEVICECONTROLPAGE_H
