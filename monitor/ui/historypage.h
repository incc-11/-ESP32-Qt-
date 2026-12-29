#ifndef HISTORYPAGE_H
#define HISTORYPAGE_H

#include <QVector>
#include <QWidget>

#include "core/types.h"

class QComboBox;
class QDateTimeEdit;
class QLabel;
class QPushButton;
class QTableView;
class QTimer;
class HistoryTableModel;
class Storage;

// 历史数据页（步骤6）：
//   - 上方筛选条：设备下拉 + 时间预设（5 分钟/15 分钟/1 小时/24 小时/全部/自定义）+ 起止 QDateTimeEdit
//   - 查询走 Storage::queryHistory（DBThread 里执行），结果回来才刷新 HistoryTableModel，界面线程不等 IO
//   - 导出 CSV：UTF-8 带 BOM（Excel 不乱码），缺失指标留空，payload 做 CSV 转义
class HistoryPage : public QWidget
{
    Q_OBJECT
public:
    explicit HistoryPage(Storage *storage, QWidget *parent = nullptr);

    // 重算相对时间范围并立即查询（切到本页 / 数据库刚就绪 / 点"查询"时调用）
    void refreshNow();
    void setDbReady(bool ready, const QString &error = QString());
    void setDbInfo(const QString &path, qint64 totalRows);

    // 把当前表格结果写成 CSV；成功返回 true，并回填导出条数
    bool exportToFile(const QString &path, QString *error, int *exportedRows) const;

public slots:
    void setDevices(const QStringList &devices);

signals:
    void exportFinished(bool ok, const QString &path, const QString &detail);

private slots:
    void onPresetChanged(int index);
    void onTimeEdited();
    void onFilterChanged();
    void onQueryClicked();
    void onExportClicked();
    void onHistoryReady(quint64 requestId, const QVector<TelemetryRow> &rows,
                        qint64 matched, bool truncated);

private:
    enum Preset {
        Preset5Min = 0,
        Preset15Min,
        Preset1Hour,
        Preset24Hour,
        PresetAll,
        PresetCustom
    };

    void buildUi();
    void syncTimeEditsToPreset();
    void scheduleQuery();
    void runQuery();
    void setStatus(const QString &text);

    Storage *m_storage = nullptr;
    HistoryTableModel *m_model = nullptr;
    QTableView *m_table = nullptr;

    QComboBox *m_deviceCombo = nullptr;
    QComboBox *m_presetCombo = nullptr;
    QDateTimeEdit *m_fromEdit = nullptr;
    QDateTimeEdit *m_toEdit = nullptr;
    QPushButton *m_queryBtn = nullptr;
    QPushButton *m_exportBtn = nullptr;
    QLabel *m_statusLabel = nullptr;
    QLabel *m_dbInfoLabel = nullptr;
    QTimer *m_debounce = nullptr;

    QString m_dbPath;
    qint64 m_dbTotal = 0;
    quint64 m_lastRequestId = 0;
    bool m_dbReady = false;
    bool m_updating = false; // 程序改控件期间屏蔽回调（避免又触发查询）
};

#endif // HISTORYPAGE_H
