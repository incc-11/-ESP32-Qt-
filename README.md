# ESP32 多传感器采集与 Qt 实时监控终端

《Qt 应用程序开发》课程设计（2026 秋季）—— 题目 13：ESP32 多传感器采集与 Qt 实时监控终端。

- `Monitor.exe`：Qt 桌面监控终端（本课程设计核心交付物）
- `Simulator.exe`：设备模拟器，扮演多个虚拟 ESP32 节点（与真实 ESP32 使用同一协议、同一个 `common/` 协议模块）

## 当前进度

| 步骤 | 内容 | 状态 |
|---|---|---|
| 1 | subdirs 工程骨架 + 公共协议 `common/protocol` + Monitor 监听并打印收到的行 | ✅ 已完成 |
| 2 | NetThread 接入（分帧→解析→结构化）+ 设备注册表 + 心跳超时判离线 | ✅ 已完成 |
| 3 | 首页设备列表（Model/View + 排序 + 状态灯 + 离线原因） | ✅ 已完成 |
| 4 | 设备模拟器 Simulator（3 节点 + 故障注入 + cmd 应答） | ✅ 已完成 |
| 5 | 实时数值卡片 + Qt Charts 曲线（时间窗 / 暂停 / 跟随选中设备） | ✅ 已完成 |
| 6 | SQLite 入库（DBThread 批量事务）+ 历史查询 + 导出 CSV | ✅ 已完成 |
| 7 | 设备控制页：下发采样周期/阈值 + ACK 配对 + 3 s 超时 + 重试 | ✅ 已完成 |
| 8 | 告警规则与告警中心（迟滞 / 双通道去重 / 确认 / SQLite 告警历史） | ✅ 已完成 |
| 9 | 通信日志页 + 通信质量统计（结构化报文日志 / 筛选 / 暂停 / 详情 / CSV 导出 + 6 项 KPI 与设备质量表） | ✅ 已完成 |
| 10 | Release 打包、README、测试证据、报告与演示视频 | 待做 |
| 拓展 | ESP32-S3 实板接入（`firmware/esp32`：真实 TCP NDJSON 协议 + 模拟数据 + 2.8" 本地显示界面，联手机热点） | ✅ 已实现（`pio run` 编译通过，待上板烧录） |

## 目录结构

```
qt_monitor.pro            顶层 subdirs 工程
common/                   设备端与 Qt 端共用代码
  protocol.h / .cpp       NDJSON 消息解析与组包（Protocol::parseLine 等）
  linebuffer.h            字节流 → 行的分帧缓冲（半包/超长/溢出规则），Monitor 与 Simulator 共用
  common.pri              被 Monitor.pro / Simulator.pro include
docs/protocol.md          协议字段、示例、会话与序号约定、入库字段映射、命令下发与应答约定
docs/firmware.md          ESP32-S3 实板固件说明（板卡与引脚、配置、编译烧录、热点设置、显示界面、上板验收清单、排查）
docs/screenshots/         各步骤验收截图（步骤3 设备表、步骤4 联调、步骤5 曲线、步骤6 历史查询、步骤7 命令下发、步骤8 告警与告警中心、步骤9 通信日志与通信质量）
monitor/                  Qt 监控终端
  Monitor.pro
  main.cpp                命令行参数解析（[端口] [--db 数据库文件]）
  mainwindow.h / .cpp     主窗口：QTabWidget（实时监控 / 告警中心 / 设备控制 / 历史数据 / 通信日志）+ 状态栏 SQLite 状态 + 告警徽标
  core/types.h            DeviceState / TelemetryRecord / TelemetryRow / CommandRecord / DeviceEvent / AlarmRecord（含级别与状态枚举）
  core/deviceregistry.h/.cpp  设备注册表：在线状态、lastSeen、心跳超时、seq 连续性、deviceUpdated 节流刷新
  core/telemetrystore.h/.cpp  遥测历史缓冲：按设备存定长采样（1200 点）+ 指标元信息（名称/单位/颜色/小数位）
  core/commandmanager.h/.cpp  命令管理器：命令规格与校验、cmd_id 分配、ack 配对、3 s 超时、重发、设备离线即失败
  core/alarmmanager.h/.cpp    告警管理器：本地规则（阈值+迟滞+严重余量）、设备事件通道、双通道去重、确认、重启清理
  core/qualitystats.h/.cpp    通信质量统计：收发帧/字节/异常帧、序号丢失/重复/乱序、丢包率与完整率、会话/重连/掉线、命令时延、5 s 滑动窗口速率（纯内存，按设备聚合）
  core/storage.h/.cpp     存储门面（主线程）：500 ms 合批缓冲、DBThread 管理、查询请求号、告警落库/载入、退出冲刷
  db/storageworker.h/.cpp 存储线程对象（DBThread）：独占 QSqlDatabase、建表建索引（telemetry + alarms）、批量事务 INSERT、历史 SELECT、告警 INSERT OR REPLACE / SELECT
  net/devicesession.h/.cpp    一条连接：按 '\n' 分帧（半包/粘包/超长保护）+ sendLine 写帧
  net/deviceserver.h/.cpp     QTcpServer + 解析分发 + 转发注册表事件 + sendCommand / ackReceived
  model/devicetablemodel.h/.cpp  设备表模型（QAbstractTableModel）：7+1 列、状态灯、排序键、离线原因
  model/historytablemodel.h/.cpp 历史表模型（QAbstractTableModel）：8 列只读、缺失指标显示 —、悬停看 payload
  model/commandlogmodel.h/.cpp   命令记录表模型（QAbstractTableModel）：7 列、等待/成功/失败/超时/未发送着色
  model/alarmtablemodel.h/.cpp   告警表模型（13 列，状态/级别着色、ToolTip）+ AlarmFilterProxyModel（视图/设备/级别筛选）
  model/logtablemodel.h/.cpp     通信日志表模型（7 列：时间/方向/级别/设备/类型/摘要/字节，环形上限 5000 条）+ LogFilterProxyModel（方向/级别/设备/关键字筛选）
  model/qualitytablemodel.h/.cpp 设备通信质量表模型（14 列：状态/收发帧/字节/丢包率/丢失/重复/乱序/异常/重连/掉线/时延/最近活跃，可排序、ToolTip 口径）
  ui/telemetrypanel.h/.cpp    实时监控面板：4 张数值卡片 + 4 张 QChart 曲线、时间窗、暂停、200 ms 刷新
  ui/historypage.h/.cpp       历史数据页：设备/时间筛选（预设 + 起止时间）、防抖查询、导出 CSV（UTF-8 BOM）
  ui/devicecontrolpage.h/.cpp 设备控制页：目标设备跟随设备表、下发采样周期/阈值、最近命令结果、“重试上次”、命令记录表
  ui/alarmcenterpage.h/.cpp   告警中心页：活动/未确认/已恢复计数、视图/设备/级别筛选、确认选中/全部确认、生效阈值卡片
  ui/commlogpage.h/.cpp       通信日志页：6 张 KPI 卡片、设备质量表、报文日志（筛选/搜索/暂停/清空/导出 CSV）+ 选中行报文详情
simulator/                设备模拟器（独立子工程，产出 bin/Simulator.exe）
  Simulator.pro
  main.cpp                命令行参数解析（--host/--port/--nodes/--period/--start）
  nodesim.h / .cpp        单个虚拟节点：连接/重连、数据生成、故障注入、cmd→ack（周期/阈值/忽略下次 cmd）、阈值/传感器事件上报
  simwindow.h / .cpp      模拟器窗口：连接参数、节点表、故障注入按钮（含「传感器故障」开关）、日志
scripts/                  验证脚本（不依赖模拟器 GUI）
  send_test.py            步骤1：发原始行
  session_test.py         步骤2：注册/遥测/序号异常/心跳超时
  table_test.py           步骤3：3 台设备在线→断连/心跳超时，验证设备表
  fake_monitor.py         步骤4：假监控端，验证模拟器的 cmd→ack 与周期切换
  db_check.py             步骤6：检查 SQLite 库（总行数/设备/seq 连续性/NULL 指标/末行样例，支持 --json）
  fake_device.py          步骤7：假设备群（t-ok / t-silent / t-range / t-late），验证 ack 配对/失败/超时/过期 ack
  sim_cmd_check.py        步骤7：假监控端直接给模拟器下发 5 条命令，验证设备侧 code=0/1/2 与周期切换
  fake_alarm_device.py    步骤8：固定温度序列的假设备 hys-01，验证迟滞/峰值/设备事件/去重
  alarm_check.py          步骤8：读取 SQLite alarms 表（状态/级别/峰值/阈值/时间/采样数），支持 --json
  comm_probe.py           步骤9：通信质量探针 probe-01（跳号/重复/乱序/非法 JSON/断开重连/心跳超时 + 可选 cmd→ack），核对通信日志页口径
firmware/esp32/           ESP32-S3 实板固件（PlatformIO + Arduino 框架，独立工程，已 gitignore .pio 与 config.h）
  platformio.ini          板卡 N16R8 / huge_app 分区 / TFT_eSPI 引脚与 ILI9341 驱动宏 / 库依赖
  include/config.example.h  热点名密码、电脑 IP、设备 ID 配置示例（复制为 config.h）
  src/main.cpp            Wi-Fi STA + TCP NDJSON 客户端、模拟传感器（同 NodeSim 算法）、cmd→ack、threshold 事件
  src/display.h / .cpp    2.8" 240×320 本地显示界面（TFT_eSPI：状态行 + 四张指标卡 + 页脚，只重绘变化区域）
bin/                      可执行文件输出目录（已 gitignore）；运行时数据库在 bin/data/monitor.db
```

## 线程与分层

```
主线程（UI）                              NetThread（QThread）
MainWindow  <── queued signals ──  DeviceServer
 ├─ TelemetryStore  (定长历史缓冲)             ├─ QTcpServer
 │    └─ TelemetryPanel (卡片 + 4×QChart)      ├─ DeviceSession × N  (分帧 / sendLine)
 ├─ Storage (存储门面：500 ms 合批缓冲)         ├─ DeviceRegistry     (在线状态/心跳扫描/seq)
 │    └─ QVector<TelemetryRow>                  └─ sendCommand()      (写 cmd 帧)
 ├─ DeviceTableModel / QSortFilterProxyModel         ↑ 解析后的 TelemetryRecord / 事件 / ackReceived
 ├─ CommandManager (cmd_id 登记 / ack 配对 / 3 s 超时 / 重发)
 │    └─ DeviceControlPage ── CommandLogModel
 ├─ AlarmManager (本地规则 + 设备事件双通道 / 去重 / 确认 / 重启清理)
 │    └─ AlarmCenterPage ── AlarmTableModel (+ AlarmFilterProxyModel)
 ├─ HistoryPage ── HistoryTableModel           DBThread（QThread）
 ├─ QualityStats (通信质量累计 / 5 s 速率窗口)  StorageWorker（独占 QSqlDatabase "monitor_storage"）
 │    └─ CommLogPage（KPI 卡片 / 质量表 / 报文日志 / 详情）
                                                 ├─ INSERT 批量事务（10 Hz×N 台设备合并写入）
                                                 ├─ SELECT 历史查询（COUNT + LIMIT 分页）
                                                 ├─ 告警 INSERT OR REPLACE（触发 / 确认 / 恢复 / 重启清理）
                                                 └─ SELECT alarms（启动载入最近 2000 条）
                                                       ↓
                                                  SQLite 文件 <exe目录>/data/monitor.db（WAL）
```

- 网络线程里只做"收字节 → 分帧 → 解析 → 更新状态 → 发信号/写帧"，不碰任何控件；
- **命令通道**：`CommandManager` 在主线程负责校验、`cmd_id` 分配、3 s 超时与重试；`sendRequested` 经队列连接转到 NetThread 调用 `DeviceServer::sendCommand()` → `DeviceSession::sendLine()` 写 socket；设备 `ack` 由 `DeviceServer::ackReceived` 排队回主线程，再按 `cmd_id + device_id` 配对；不匹配/已过期的 ack 只走 `lateAck` 写日志；
- **告警**：`AlarmManager` 在主线程，遥测经 `TelemetryStore` 后同步评估本地规则，`DeviceServer::eventReceived` 排队回主线程进设备事件通道；`alarmPersist` → `Storage::saveAlarm()` → 队列连接写 DBThread；开库成功后 `Storage::requestAlarms()` 取回历史，`alarmsLoaded` 排队回主线程交给 `AlarmManager::loadHistory()`；
- **数据库连接只在 DBThread 里创建和使用**：`QSqlDatabase::addDatabase("QSQLITE", "monitor_storage")` 在 `StorageWorker::open()`（跑在 DBThread）中调用，主线程从不碰 `QSqlDatabase`；跨线程只传结构体与请求号；
- **通信日志**：`MainWindow::logEntry(LogEntry)` 是唯一日志入口，把同一事件同时写进两处——实时监控页下方的 `QPlainTextEdit` 文本日志（格式与步骤2~8 完全一致）和通信日志页的结构化日志表；质量数字由主线程的 `QualityStats` 在收到帧/发出命令/掉线/收到 ack 时同步累计，通信日志页 1 s 定时刷新卡片与质量表（见下文步骤9）；
- 跨线程的结构体（`DeviceState`、`TelemetryRecord`、`TelemetryRow`、`QVector<TelemetryRow>`、`DeviceEvent`、`AlarmRecord`、`QVector<AlarmRecord>`）在构造时用 `qRegisterMetaType` 注册；
- 退出顺序：`MainWindow` 先用 `BlockingQueuedConnection` 调 `DeviceServer::shutdown()` 并回收 NetThread（不再有新遥测），再调 `Storage::shutdown()` 把缓冲剩余数据阻塞写库、在 DBThread 内关库并 `removeDatabase`，最后 `quit()/wait()` 回收 DBThread。

## 构建环境

- Qt 5.12.11（MinGW 7.3.0 64-bit），Qt Creator 或命令行
- 模块：`core gui widgets network charts sql`（数据库用 Qt SQL 的 QSQLITE 驱动，驱动文件 `plugins/sqldrivers/qsqlite.dll`）
- C++11

### Qt Creator

用 Qt Creator 打开 `qt_monitor.pro`，选择 `Desktop Qt 5.12.11 MinGW 64-bit` 套件，构建即可。

### 命令行（Git Bash）

调用 `mingw32-make` 时要指定 `SHELL=cmd.exe`，否则 make 会去找 Git 自带的 sh 而报 `unexpected end of file`：

```bash
export PATH="/c/Qt/Qt5.12.11/5.12.11/mingw73_64/bin:/c/Qt/Qt5.12.11/Tools/mingw730_64/bin:$PATH"
mkdir -p build && cd build
qmake ../qt_monitor.pro -spec win32-g++ "CONFIG+=release"
mingw32-make SHELL=cmd.exe -j4
```

> 如果用户名是中文且出现 `Cannot find file: C:\Users\???\...`，是 qmake 写 Makefile 时把中文路径转成了 `?`。
> 用 `subst` 映射一个纯英文盘符再构建即可：`subst T: "C:\Users\<用户名>\Desktop\QT\ESP32-Qt-Monitor"`，然后 `cd /t` 构建。

## 运行验证

`Monitor.exe` 是 GUI 程序，qDebug 默认走调试输出；命令行里看日志加 `QT_ASSUME_STDERR_HAS_CONSOLE=1`，窗口日志区始终可见。

```bash
./bin/Monitor.exe 9000                            # 默认库：bin/data/monitor.db
./bin/Monitor.exe 9000 --db D:/temp/other.db      # 指定数据库文件（目录不存在会自动创建）
```

## 设备模拟器（步骤4）

`Simulator.exe` 与 `Monitor.exe` 同级输出到 `bin/`，本机双进程即可完整演示（无需 ESP32 开发板）：

```bash
./bin/Monitor.exe 9000
./bin/Simulator.exe --host 127.0.0.1 --port 9000 --nodes 3 --period 1000 --start
```

不带参数直接双击也可以：在窗口里改主机/端口/节点数/上报周期，点「启动模拟」。`--start` 只是省去这一次点击。

**三个虚拟节点的人设**（`SimWindow::makeProfile` → `NodeSim::Profile`）：

| 设备 | 温度基线/幅值 | 特点 | 用途 |
|---|---|---|---|
| sim-01 | 24 ℃ / 2.0 | 正常设备 | 常规演示 |
| sim-02 | 33.5 ℃ / 4.0 | 偏高，偶尔冲过 38 ℃ | 后续步骤的阈值告警 |
| sim-03 | 21 ℃ / 1.5 | 每 60 s 主动断线一次 | 断线判定与自动重连 |
| sim-04… | 按序号取不同基线 | 多节点扩展 | 演示多节点接入 |

**数据生成**（`NodeSim::stepData`，不是纯 `rand()`）：温度 = 基线 + 周期 120 s 的缓慢正弦 + 阻尼随机游走（每步 ±0.3）；湿度跟随温度反向变化；光照按本机时间做 6:00–18:00 的昼夜正弦（夜间 0~50 lx）；CO₂ 在 600 附近游走，限幅 400~1200。每次周期推进 `m_phaseSec += periodMs/1000`，所以改采样周期后曲线快慢也跟着变。

**连接与协议行为**：连接成功后先发 `hello`，随后按周期发 `telemetry`、每 5 s 发 `heartbeat`（`telemetry.seq` 从 1 连续递增；心跳单独计数，不进丢包统计）；断开/连接失败 3 s 后自动重连（可勾选关闭）；重连后序号从 1 重新开始。收到 `cmd` 后立即回 `ack`：

- `set_sample_period {ms}`：100~10000 合法 → `ack status=ok, msg=sample_period_ms=500`，并**真的**把上报定时器改成新周期；越界 → `error, code=2`；
- `set_threshold {temp_high, humi_high, co2_high}`：温度 0~80 ℃、湿度 20~100 %、CO₂ 400~5000 ppm 合法 → `ack ok, msg="temp_high=… humi_high=… co2_high=…"` 并保存阈值（供步骤8 生成 `event`）；缺字段/越界 → `error, code=2`；
- 其它命令名 → `error, code=1, msg=未知命令：…`。

**设备侧事件上报（步骤8）**：每次遥测发完后，模拟器用同一套阈值与回差评估 temp/humi/co2，越限时主动发 `event`（先发 `telemetry` 再发 `event`）：

- 越过上限且该指标当前未处于事件活动态 → `event:"threshold", state:"active", metric, value, threshold, level`；`level` 按 `value ≥ 上限 + 严重余量` 取 `critical`，余量与监控端一致（温度 3.0 ℃ / 湿度 8.0 % / CO₂ 300 ppm）；
- 回落到 `≤ 上限 − 回差` → 发 `state:"cleared"`（回差与监控端一致：0.5 ℃ / 2.0 % / 50 ppm）；
- 先遥测后事件，所以监控端总是先由本地规则建单，紧随其后的设备 `active` 事件命中双通道去重；`cleared` 只恢复设备通道自己建的告警，不会误关本地规则告警；
- `event.seq` 单独计数（从 1 起），重连后归零，三个指标的 active 标志同时复位；修改阈值（`set_threshold` ack ok）后即按新阈值判断。

**故障注入**（按钮作用于表格中选中的节点；「传感器故障」是可勾选开关，立即上报；其余作用于下一次上报/心跳/收到的 `cmd`）：

| 按钮 | 设备端行为 | 监控端应有反应 |
|---|---|---|
| 非法 JSON | 发一行缺右括号的 `telemetry` | `[bad] JSON 解析失败…`，设备仍在线 |
| 半包拆发 | 一帧拆两段写，间隔 300 ms | 拼接后正常 `[data]`，不产生非法帧 |
| 重复 seq | 复用上一个 `telemetry.seq` | `[warn] 序号重复 …` |
| 立即断线 | `abort()` 当前连接 | `[offline] 连接断开`，3 s 后 `[online]` |
| 暂停遥测 | 停发 `telemetry`（心跳照发） | 仍在线，数值不再更新 |
| 暂停心跳 | 停发 `heartbeat` | 12 s 后 `[offline] 心跳超时…`，恢复后自动 `[online]` |
| 忽略下次 cmd | 收到下一条 `cmd` 时不执行也不回 `ack` | 3 s 后 `[cmd] 超时指令…`，可点「重试上次」 |
| 传感器故障 | 勾选：立即发 `event sensor_fault active critical`；取消勾选：发 `cleared`（未连接时拒绝并回弹按钮） | `[alarm] 触发 … 传感器故障 · 严重 · 来源 设备上报`；取消后 `[alarm] 恢复 …` |

### 步骤4 验证（保留）

1. 启动 Monitor 与 Simulator（见上），Monitor 设备表出现 3 行绿色"在线"，日志持续滚动 `[data] sim-0x seq=…`，状态栏 `连接 3 ｜ 在线 3/3`。
2. 依次点击故障注入按钮，对应日志见上表；实测记录：
   - 非法 JSON → `[bad] … JSON 解析失败：invalid termination by number（偏移 63）`
   - 半包拆发 → 无 `[bad]`，`[data] sim-01 seq=38/39` 正常
   - 重复 seq → `[warn] 序号重复 sim-01：seq=39 重复上报`
   - 立即断线 → `[offline] sim-01 原因：连接断开` → 3 s 后 `[online] sim-01 peer=127.0.0.1:49995`
   - 暂停遥测 + 暂停心跳 → 14 s 后 `[offline] sim-01 原因：心跳超时（12000 ms 内无任何有效报文）` → 恢复心跳 → `[online]` → 恢复遥测 → 数据续传
3. 不经过 Monitor 验证 `cmd`：`python scripts/fake_monitor.py 16`（先用 `taskkill /IM Monitor.exe` 停掉监控端，模拟器会每 3 s 重试接入）。实测：`ack c-test-1 ok 0 sample_period_ms=500`、`ack c-test-2 error 1 未知命令：no_such_cmd`，且 sim-01 的遥测间隔从 `1.0 s` 变为 `0.5 s`。

界面截图：`docs/screenshots/step4_simulator.png`、`docs/screenshots/step4_monitor_with_simulator.png`。

## 真实 ESP32-S3 开发板接入（firmware/esp32）

> 状态：固件已通过 `pio run` 编译（RAM 15.1% / Flash 32.3%，`firmware.bin` 1,028,352 字节），**尚未上板烧录与联调**（板子未接电脑）。完整说明、引脚表、排查与上板验收清单见 `docs/firmware.md`。

- **板卡**：LCDWiki 2.8inch ESP32-S3 Display（ES3C28P，标签 FBBA0125002）——ESP32-S3 N16R8（16 MB Flash + 8 MB OPI PSRAM）、2.8" 240×320 IPS ILI9341（4 线 SPI）、FT6336G 电容触摸、2.4 GHz Wi-Fi、Type-C、TF 卡槽、扬声器座。
- **接入方式**：设备端作为 TCP 客户端连手机 2.4 GHz 热点，再主动连接电脑 `Monitor.exe` 的 `9000` 端口，按 `docs/protocol.md` 收发 NDJSON。**Monitor 零代码改动**：设备以 `esp32-01` 自动出现在设备表 / 实时曲线 / 历史库 / 设备控制 / 告警中心 / 通信质量统计中。
- **固件行为**（与 `Simulator` 的 `NodeSim` 对齐）：`hello → telemetry（默认 1000 ms，可由 set_sample_period 修改并真正切换定时器）→ heartbeat（5 s）`；`set_sample_period`（100~10000 整数）与 `set_threshold`（0~80 / 20~100 / 400~5000）回 `ack`，未知命令 `code=1`、参数越界 `code=2`；每次遥测后按阈值 + 回差评估 `threshold active/cleared` 事件（回差 0.5 ℃ / 2 % / 50 ppm，严重余量 3 ℃ / 8 % / 300 ppm）；断线 3 s 重连、Wi-Fi 掉线 10 s 重试、每次新连接 `telemetry.seq` 从 1 重新计数。
- **传感器说明**：板子没有环境传感器且暂无外接模块，`temp/humi/light/co2` 由固件按与 `NodeSim`（sim-01 人设）相同的算法在板子上实时模拟；网络、协议、命令应答、阈值事件与本地显示是真实运行的。屏幕页脚固定标注 `local UI | sensor feed: simulated`，报告与答辩请如实说明；以后接实体传感器只需替换 `stepData()` 读数来源并把 `UiState::simulated` 置 `false`。
- **本地显示界面**（TFT_eSPI + ILI9341，240×320 竖屏，ASCII 文案不占中文字库）：标题 `ESP32-S3 NODE` + 设备 ID；状态行 `WiFi <ip>`（未连上显示 `WiFi connecting..`）与 `TCP ON / TCP --`；四张指标卡 `TEMP/HUMI/LIGHT/CO2` 大号数值 + `lim` 阈值（超阈值变红显示 `OVER`）；页脚 `seq/period/ack`、`ALM T>… H>… CO2>…` 生效阈值、`peer host:port` 与 RSSI、`local UI | sensor feed: simulated`。200 ms 刷新一次但只重绘发生变化的文本区域。
- **引脚**（来自《引脚资料.docx》/ LCDWiki Wiki，详见 `docs/firmware.md`）：LCD `CS=10 / DC=46 / SCK=12 / MOSI=11 / MISO=13 / RST=EN / BL=45`；调试日志同时写 USB CDC（Type-C，GPIO19/20）与 UART0（TX=43 / RX=44，4P 串口座）；触摸（16/15/18/17）、音频、SD 卡、RGB 灯、扩展口（GPIO2/3/14/21）本固件未使用。
- **配置**：`cp firmware/esp32/include/config.example.h firmware/esp32/include/config.h`，填手机热点名/密码（热点需 2.4 GHz）与电脑在热点下的 IPv4（`ipconfig`，Android 热点常见 `192.168.43.x`、iPhone `172.20.10.x`、Windows 移动热点 `192.168.137.1`）；`config.h` 已加入 `.gitignore`。
- **构建 / 烧录**：`python -m platformio run -d firmware/esp32`（编译，首次约 1 分钟、增量约 30 s）；`-t upload` 烧录（Type-C 数据线；自动下载不生效时按住 BOOT 点按 RESET 再松开）；`python -m platformio device monitor -d firmware/esp32 -b 115200` 看串口日志。
- **环境备注**：中文用户名会让链接器找不到 `esp32s3.peripherals.ld`（路径乱码）；PlatformIO 核心目录已移到 `C:\pio` 并设置了用户环境变量 `PLATFORMIO_CORE_DIR=C:\pio`，平台解析为 `espressif32 9.0.0`（Arduino core 3.x）、`TFT_eSPI 2.5.43`、`ArduinoJson 6.21.6`。换机器时核心目录与工程路径保持纯英文，或 `subst` 映射盘符。
- **已验证 / 未验证**：已验证 = 编译链接通过（仅 1 条"缺少 config.h"提示与 core 头文件自带警告）、帧格式与 `common/protocol.cpp` / `NodeSim` 逐字段核对一致；未验证 = 上板烧录、屏幕显示、与 Monitor 的真实联调（待板子接电脑后按 `docs/firmware.md` 验收清单逐项过）。

## 通信日志页与通信质量统计（步骤9）

### 界面布局（当前）

顶部 `QTabWidget` 增加第五个页签 `通信日志`，顺序为 `实时监控 / 告警中心 / 设备控制 / 历史数据 / 通信日志`。页内为垂直 `QSplitter`（初始 300 / 470）：上部是 KPI 卡片 + 设备通信质量表，下部是报文日志（工具栏 + 日志表 + 选中行报文详情）。

```
┌ 实时监控 ┬ 告警中心 ┬ 设备控制 ┬ 历史数据 ┬ 通信日志 ─────────────────────────────────────────────┐
│ 通信日志与通信质量  按帧与设备汇总收发质量（口径见卡片 / 质量表悬停提示）· 统计只保存在本次运行内存中   已暂停 · 待显示 136 条  日志 445 条（筛选后 445 条 · 上限约 5,000）│
│ ┌ 接收帧 ─────────┐┌ 发送帧 ─────────┐┌ 非法 · 异常帧 ──┐┌ 序号完整率 ──────┐┌ 命令往返时延 ───┐┌ 在线设备 ────────┐│
│ │ 183 帧          ││ 1 帧            ││ 1 帧            ││ 98.0%            ││ 11.0 ms          ││ 3 / 4 台          ││
│ │ 3.6 帧/s · 116 B││ 0.0 帧/s · 累计 113 B││ 占接收 0.55% · 每千帧 5.5 次 ││ 收到 149 · 丢失 3 · 重复 1 · 乱序 1 ││ 最近 11 ms · 最大 11 ms · 1 次 ack ││ 会话 5 次 · 掉线 2 次（超时 1）││
│ └─────────────────┘└─────────────────┘└─────────────────┘└──────────────────┘└──────────────────┘└───────────────────┘│
│ 设备通信质量  每个设备一行 · 点击表头排序 · 丢包率按遥测序号缺口计算 · 悬停行查看完整统计口径    设备 4 台 · 在线 3 · 收帧 888 · 异常 1  [重置统计]│
│ ┌────────┬──────┬─────┬────┬────────┬──────┬────┬────┬────┬────┬────┬────┬──────────┬──────────┐│
│ │ 设备    │ 状态 │ 收帧│ 发帧│ 收字节 │ 丢包率│ 丢失│ 重复│ 乱序│ 异常│ 重连│ 掉线│ 平均时延  │ 最近活跃  ││
│ │ probe-01│ 离线 │ 13  │ 0  │ 1.6 KB │ 21.4%│ 3  │ 1  │ 1  │ 1  │ 1  │ 2  │ —        │ 37 秒前  ││
│ │ sim-01  │ 在线 │ 57  │ 1  │ 6.4 KB │ 0.0% │ 0  │ 0  │ 0  │ 0  │ 0  │ 0  │ 11.0 ms  │ 刚刚     ││
│ └────────┴──────┴─────┴────┴────────┴──────┴────┴────┴────┴────┴────┴────┴──────────┴──────────┘│
│ 报文日志  按帧记录收发原始报文；连接 / 告警 / 命令 / 异常等系统条目同表呈现   方向[全部方向▾] 级别[全部级别▾] 设备[全部设备▾] [搜索摘要 / 类型 / 原始报文] [暂停][清空][导出 CSV]│
│ ┌───────────────┬────┬────┬────────┬─────────┬──────────────────────────────────────┬─────┬──────────────────────────────┐│
│ │ 时间           │方向│级别│ 设备    │ 类型    │ 摘要                                  │ 字节│ 报文详情                      ││
│ │ 13:32:16.523  │系统│信息│ sim-01 │ CMD     │ [cmd] → sim-01 set_sample_period(ms=1000) cmd_id=cmd-0001 │ — │ 2026-12-30 13:32:16.533 发送 信息 设备 sim-01 类型 CMD 113 字节 ││
│ │ 13:32:16.523  │发送│信息│ sim-01 │ CMD     │ → sim-01 set_sample_period(ms=1000) cmd_id=cmd-0001       │ 113 │ {"cmd_id":"cmd-0001","device_id":"sim-01","name":"set_sample_period",…} ││
│ │ 13:32:16.533  │接收│成功│ sim-01 │ ACK     │ cmd_id=cmd-0001 ok code=0 · sample_period_ms=1000         │ 125 │ （QPlainTextEdit 只读等宽，不换行，可滚动 / 复制）││
│ └───────────────┴────┴────┴────────┴─────────┴──────────────────────────────────────┴─────┴──────────────────────────────┘│
└──────────────────────────────────────────────────────────────────────────────────────────────────────────────┘
```

- **标题行**：标题 + 口径提示 + 右侧 `已暂停 · 待显示 N 条`（琥珀粗体，仅暂停时可见）与 `日志 N 条（筛选后 M 条 · 上限约 5,000）`；
- **6 张 KPI 卡片**（`QFrame#statCard`：标题 11 px 灰 + 数值 18 px 粗 + 副行 11 px 灰；每张卡悬停 ToolTip 写口径）：
  - `接收帧`：`N 帧` / `X 帧/s · 平均 Y B/帧`；
  - `发送帧`：`N 帧` / `X 帧/s · 累计 B`；
  - `非法 · 异常帧`：`N 帧` / `占接收 X% · 每千帧 Y 次`（有坏帧红字；=0 且已收帧绿字；无合法接收帧时提示"尚无合法接收帧"）；
  - `序号完整率`：`XX.X%` / `收到 N · 丢失 N · 重复 N · 乱序 N`（无丢失绿；丢包率 ≥ 5% 红、否则琥珀；尚未收到遥测显示 `—`）；
  - `命令往返时延`：`X ms`（平均）/ `最近 X ms · 最大 Y ms · N 次 ack`（无 ack 显示 `—`；平均 > 500 ms 琥珀否则绿）；
  - `在线设备`：`在线 / 已登记 台` / `会话 N 次 · 掉线 N 次（超时 N）`（全部在线绿、部分在线琥珀）；
- **设备通信质量表**（`QualityTableModel`，14 列）：`设备 / 状态 / 收帧 / 发帧 / 收字节 / 丢包率 / 丢失 / 重复 / 乱序 / 异常 / 重连 / 掉线 / 平均时延 / 最近活跃`；`QSortFilterProxyModel` 排序启用（默认按设备名升序，点击表头切换）；设备集合不变时原位 `dataChanged` 刷新，不打断排序与选中；状态 `在线` 绿 / `离线` 灰；丢包率 0 绿、≥ 5% 红、其余琥珀，无遥测 `—`；异常帧 > 0 红字；悬停行 ToolTip 给出该设备的完整计数（各类型帧数、收发字节、丢失公式 `丢失 / (收到 + 丢失)`、重连 = 会话 − 1、掉线含超时、平均/最近/最大时延与 ack 次数）；右上 `重置统计` 清空计数与速率窗口（日志保留），重置时**仍在线设备的在线状态保留**（不重新发 hello，重新置灰会被误显示为离线）；
- **报文日志工具栏**：标题「报文日志」+ 说明 + `方向`（全部方向 / 接收 RX / 发送 TX / 系统 SYS）+ `级别`（全部级别 / 错误 / 警告 / 成功 / 信息）+ `设备`（全部设备 + 设备清单，随新设备动态补齐）+ 搜索框（`摘要 / 类型 / 设备 / 原始报文` 子串，忽略大小写）+ `暂停/继续` + `清空` + `导出 CSV`；
- **报文日志表**（`LogTableModel` + `LogFilterProxyModel`，7 列）：`时间 HH:mm:ss.zzz / 方向 / 级别 / 设备 / 类型 / 摘要 / 字节(bytes 含结尾 '\n'，系统条目显示 —)`；方向着色：接收蓝 `#1d4ed8`、发送青 `#0f766e`、系统灰；级别着色：信息灰、成功绿 `#15803d`、警告琥珀 `#b45309`、错误红 `#b91c1c`；错误行浅红底 `#fef2f2`、警告行浅琥珀底 `#fffbeb`；摘要按级别着色；悬停显示完整摘要与原文；
- **报文详情**（右下 `QFrame#detailCard`）：`报文详情` 标题 + 一行元信息（`日期 时间　方向　级别　设备 X　类型 Y　N 字节 / 系统条目`）+ 只读等宽 `QPlainTextEdit`（不换行，横滚）显示该条原文：接收/发送帧为原始 JSON 报文，系统条目为整行日志文本；在日志表选中一行即刷新；
- **自动跟随**：追加前视图在底部才自动滚到最新（用户向上翻看历史时不抢滚动条）；改筛选条件、暂停后点继续、页签重新切回（此前处于贴底状态）都会回到最新一条；隐藏期间沿用隐藏前的跟随状态（`m_followTail` + `showEvent`），不会被"隐藏时滚动条范围不更新"卡住；
- **清空**：清空日志表、暂停缓冲与详情，不影响质量统计。

### 统计口径（`QualityStats`，界面卡片 / 表格 / ToolTip / 文档同源）

| 指标 | 口径 | 记录入口（主线程） |
|---|---|---|
| 接收帧 | `Protocol::parseLine` 解析成功的帧：hello / telemetry / heartbeat / event / ack（设备侧不应上送的 cmd 帧只记日志，不计接收帧也不在此计异常帧，由随后的 `badFrame` 统一计） | `MainWindow::onRawLine` → `recordHello / recordTelemetry / recordHeartbeat / recordEvent / recordAck` |
| 发送帧 | 监控端实际发出并成功解析为 `cmd` 的帧（被校验拒绝 / 未下发 / 设备离线的不算） | `onRawTxLine` → `recordCommandTx` |
| 非法 · 异常帧 | 传输层坏帧（帧超长 / 接收缓冲溢出） + 协议层校验失败（非 JSON、缺字段、未知类型、非法值、方向错误等） | `MainWindow::onBadFrame` → `recordBadFrame(deviceId)`；`deviceId` 由 `peer → device_id` 映射（hello 绑定后插入、`onPeerDisconnected` 移除）归属，hello 之前的坏帧只计总数、不归属设备 |
| 序号丢失 | 同一会话（两次 hello 之间）`telemetry.seq` 向前跳变时缺少的条数：`gap = seq − lastSeq − 1`；`hello` 把 `lastSeq` 复位为 −1，新会话从 1 重新计数不算丢包 | `recordTelemetry` |
| 重复 / 乱序 | `seq == lastSeq` 记重复 1；`seq < lastSeq` 且非重复记乱序 1；只单列，**不计入丢失**，也不回退 `lastSeq` | `recordTelemetry` |
| 丢包率 / 完整率 | 丢包率 = `丢失 / (收到遥测 + 丢失)`；完整率 = `1 − 丢包率`（心跳、事件、hello 不参与） | `DeviceQuality::lossRate / completeness` |
| 会话 / 重连 | 会话 = 该设备 hello 次数；重连 = `max(0, 会话 − 1)` | `recordHello` |
| 掉线 / 超时掉线 | 在线 → 离线的状态迁移各计 1 次（重复离线事件不多计）；离线原因含「心跳超时」另计 `timeoutOffline` | `onDeviceOnline` / `onDeviceOffline` → `setOnline` |
| 命令往返时延 | 命令发出 → 收到匹配 ack 的毫秒差（`status=ok` 与 `status=error` 均计入；超时 / 未送达不计）；平均 = 累计 / ack 次数，另记最近与最大 | `onCommandFinished`（Ok/Error）→ `recordRtt` |
| 收发速率 | 5 s 滑动窗口（`kRateWindowMs = 5000`，每条样本入队并剔除滑出窗口者，队列上限 20000）；窗口未满 5 s 时按实际运行秒数折算、最少按 1 s | `rxFramesPerSec / txFramesPerSec / rxBytesPerSec / txBytesPerSec` |
| 重置统计 | 清零全部计数、速率窗口与起点；仍在线设备保留在线状态；日志表与已记录日志不受影响（"统计只保存在本次运行内存中"，重启归零） | `CommLogPage::onResetStats` → `reset` |

### 结构化日志（`LogEntry` / `LogTableModel`）

- **同一事件源**：`MainWindow::logEntry(const LogEntry &)` 是统一出口——同一事件既写实时监控页下方的 `QPlainTextEdit` 文本日志（格式与步骤 2~8 完全一致：`[online]`、`[rx]`、`[tx]`、`[cmd]`、`[alarm]`、`[bad]` …），又调用 `CommLogPage::appendEntry` 写入通信日志页；`logLine()` 仅写文本日志（现在只用于 `[data]` 行：遥测的结构化记录已由 `onRawLine` 的 `TELEMETRY` 帧条目承担，避免同一条遥测在日志表里重复两行）；
- `LogEntry`：`ms`（毫秒时间戳）、`direction`（`LogDirection::Rx / Tx / Sys`）、`level`（`LogLevel::Info / Ok / Warn / Error`）、`deviceId`、`type`（大写标签）、`summary`（表格摘要）、`text`（系统条目整行文本）、`raw`（报文原始 JSON 行）、`peer`、`bytes`（帧字节数，含 '\n'）；已用 `Q_DECLARE_METATYPE` 注册；
- 条目来源：

| 事件 | 方向 | 级别 | 类型 | 摘要示例 |
|---|---|---|---|---|
| 收到的合法帧 | 接收 | 信息（ack ok 成功；event sensor_fault critical / 协议错误 警告 / 错误） | `HELLO` / `TELEMETRY` / `HEARTBEAT` / `EVENT` / `ACK` / `RAW` | `fw=1.0 sensors=[temp humi …]`、`seq=195 temp=35.7 humi=41.8 light=1095 co2=594`、`ev threshold active warning · msg`、`cmd_id=cmd-0001 ok code=0 · sample_period_ms=1000` |
| 协议校验失败 / 传输层坏帧 | 系统 | 警告（解析失败条目 RAW）/ 错误（`[bad]` 条目） | `RAW` / `BAD` | `未通过协议解析：JSON 解析失败：unterminated object（偏移 52）`、`[bad] 127.0.0.1:32174 \| JSON 解析失败：…` |
| 发出的命令帧 | 发送 | 信息 | `CMD` | `→ sim-01 set_sample_period(ms=1000) cmd_id=cmd-0001` |
| 命令入队 / ack 成功 / 失败超时 / 迟到 ack | 系统 | 信息 / 成功 / 错误 / 警告 | `CMD` | `[cmd] ack ✓ … 成功 11 ms`、`[cmd] 超时 …`、`[cmd] 忽略 ack…` |
| 监听 / 连接 / 断开 / 备注 | 系统 | 信息 / 警告 / 错误 | `LISTEN` / `ONLINE` / `OFFLINE` / `NOTE` | `[online] sim-01 peer=…`、`[offline] probe-01 原因：心跳超时（12000 ms 内无任何有效报文）` |
| 序号异常 / 未知设备 | 系统 | 警告 | `SEQ` / `DROP` | `[warn] 序号重复 …` |
| 告警触发 / 确认 / 恢复、事件 | 系统 | 警告（严重/错误 为错误）/ 信息 / 成功 | `ALARM` / `EVENT` | `[alarm] 触发 alm-0004 …`、`[event] sim-01 sensor_fault …` |
| 数据库、导出、设备控制提示 | 系统 | 成功 / 错误 / 信息 | `DB` / `EXPORT` / `CMD` | `[export] 通信日志已导出 665 条 → …` |

- **环形上限**：`LogTableModel::kMaxRows = 5000`，`kDropRows = 200`——超过 `5000 + 200` 时一次性 `beginRemoveRows(0, 199)` 丢弃最旧一批（不逐条移除，避免频繁布局）；导出与计数均以当前模型（筛选后）为准；
- **暂停**：暂停期间新条目进入 `CommLogPage::m_pending`（上限 `kMaxPending = 5000`，超过时一次丢最旧 10%），标题行右侧显示 `已暂停 · 待显示 N 条`，日志表不追加；点 `继续` 时 `appendBatch` 一次补入并滚到底部；暂停不影响质量统计（统计按帧实时累计，不是从日志表算的）。

### 筛选、详情与导出

- 四个筛选条件为**与**关系：方向精确匹配、级别精确匹配、设备精确匹配（空 / −1 = 全部）、关键字对 `summary / type / deviceId / raw` 做忽略大小写子串匹配；改动任一条件后定位到最新一条匹配记录，计数标签显示 `日志 总条数（筛选后 M 条 · 上限约 5,000）`；
- 选中行 → 右下详情刷新（用 `QItemSelectionModel::selectionChanged` 而不是 `currentRowChanged`：鼠标按下时 `currentRowChanged` 早于行选择命令发出，此刻 `hasSelection()` 仍为 false，会读不到选中行）；被筛掉的选中行会自动清空详情；
- **导出 CSV**（`导出 CSV`）：导出**当前筛选结果**（按显示顺序），默认路径 `<exe目录>/data/exports/commlog_yyyyMMdd_HHmmss.csv`，可改路径；编码 UTF-8 **带 BOM**，行尾 CRLF，8 列：

```csv
时间,方向,级别,设备,类型,字节,摘要,原始报文
2026-12-30 13:32:16.533,接收,成功,sim-01,ACK,125,"cmd_id=cmd-0001 ok code=0 · sample_period_ms=1000","{""type"":""ack"",""device_id"":""sim-01"",…}"
```

  - 时间 `yyyy-MM-dd HH:mm:ss.zzz`，方向 / 级别为中文（接收/发送/系统；信息/成功/警告/错误），字段按 CSV 规则转义（双引号翻倍、含逗号/引号/换行时加引号）；系统条目字节列留空；导出完成 / 失败（含"当前筛选结果为空，无可导出条目"）通过 `notice` 信号写回主日志 `[export] …`（成功绿 / 失败红）；
  - 导出只读内存日志模型，不写 SQLite；脚本 `comm_probe.py` 与导出文件可用于离线核对。

### 步骤9 验证（当前）

```bash
export PATH="/c/Qt/Qt5.12.11/5.12.11/mingw73_64/bin:$PATH"
# ① 干净验证库启动 Monitor（避免污染演示库 bin/data/monitor.db）
./bin/Monitor.exe 9000 --db build/s9_final.db
# ② 3 节点模拟器
./bin/Simulator.exe --start --nodes 3 --period 1000 --port 9000
# ③ 探针（跳号/重复/乱序/非法 JSON/断开重连/心跳超时；--hold > 12 s 才会看到超时离线）
python scripts/comm_probe.py 9000 --device probe-01 --hold 20
```

`comm_probe.py` 时间线：会话 1 `hello` → `seq=1..4` 正常 → `seq=8`（缺 5,6,7：丢失 3）→ `seq=8`（重复 1）→ `seq=7`（乱序 1）→ `seq=9`、`seq=10` → 一行缺右括号的非法 JSON（非法帧 1，归属 probe-01 异常 1）→ 主动断开（掉线 1）→ 1.6 s 后重连 `hello`（会话 2，重连 1）→ `seq=1,2`（新会话从头，不判丢包）→ 静默等待 12 s 心跳超时判离线（掉线 2，其中超时 1）；脚本后台线程收到 `cmd` 后 2 ms 回 `ack ok`，可用于统计命令时延。

实测记录（最终版 `bin/Monitor.exe`，2026-12-30 13:31~13:37，验证库 `build/s9_final.db` / `build/s9_reset.db`，主库 `bin/data/monitor.db` 未动）：

| 检查项 | 结果 |
|---|---|
| 探针统计口径 | 探针结束后质量表 `probe-01` 行：`离线 / 收帧 13 / 发帧 0 / 收字节 1.6 KB / 丢包率 21.4% / 丢失 3 / 重复 1 / 乱序 1 / 异常 1 / 重连 1 / 掉线 2 / 平均时延 —`；对应 KPI `序号完整率 97.3%（收到 107 · 丢失 3 · 重复 1 · 乱序 1）`、`非法 · 异常帧 1 帧（占接收 0.77% · 每千帧 7.7 次）`、`在线设备 3 / 4 台（会话 5 次 · 掉线 2 次（超时 1））`——丢失 3 / (11 + 3) = 21.4%、完整率 97.3% 与手算一致（截图 `step9_commlog_overview.png`） |
| 命令往返时延 | 设备控制页对 `sim-01` 下发采样周期 1000 ms：`[cmd] ack ✓ cmd_id=cmd-0001 sim-01 set_sample_period(ms=1000) 成功 11 ms`；`发送帧 1 帧（累计 113 B）`、`命令往返时延 11.0 ms（最近 11 ms · 最大 11 ms · 1 次 ack）`、`sim-01 发帧 1 / 平均时延 11.0 ms`；日志表同屏可见 `系统 CMD [cmd] → …`、`发送 CMD → sim-01 set_sample_period(ms=1000) cmd_id=cmd-0001`、`接收 ACK cmd_id=cmd-0001 ok code=0 …`、`系统 CMD [cmd] ack ✓ …` 四条（截图 `step9_commlog_overview.png`） |
| 关键字筛选 + 详情 | 搜索框输入 `cmd-0001` → 只剩 4 行（3 条 CMD 系统/发送条目 + 1 条 ACK 帧）；点选「发送」行：详情元信息 `2026-12-30 13:32:16.533　发送　信息　设备 sim-01　类型 CMD　113 字节`，原文 `{"cmd_id":"cmd-0001","device_id":"sim-01","name":"set_sample_period",…}`（截图 `step9_keyword_detail.png`） |
| 级别筛选 + 详情 | 级别切「错误」→ `日志 939 条（筛选后 1 条）`，只剩 `13:31:39.152 系统 错误 probe-01 BAD [bad] 127.0.0.1:32174 \| JSON 解析失败：unterminated object（偏移 52）`，选中行详情 `类型 BAD　系统条目` + 原文（截图 `step9_filter_error.png`） |
| 暂停 / 继续 | 点「暂停」：按钮变「继续」、标题行显示 `已暂停 · 待显示 136 条`、日志表停在 `日志 445 条（筛选后 445 条）`、质量表与 KPI 照常每秒刷新（截图 `step9_paused.png`）；点「继续」：缓冲一次补入，提示消失、按钮恢复「暂停」、表格回到底部 `日志 624 条（筛选后 624 条）`（截图 `step9_resumed.png`） |
| 导出 CSV | 点「导出 CSV」→ 原生保存对话框默认 `bin/data/exports/commlog_20261230_133423.csv`，回车确认：`[export] 通信日志已导出 665 条 → …\bin\data\exports\commlog_20261230_133423.csv`（绿色成功条目，截图 `step9_exported.png`）；文件 154713 字节：UTF-8 BOM、666 行 CRLF（表头 + 665 数据行）、每行 8 列、表头 `时间,方向,级别,设备,类型,字节,摘要,原始报文`；方向 接收 625 / 系统 39 / 发送 1，级别 信息 638 / 警告 14 / 成功 12 / 错误 1；类型 TELEMETRY 515、HEARTBEAT 98、SYS 11、HELLO 7、ONLINE 7、ALARM 6、EVENT 6、OFFLINE 4、SEQ 3、CMD 3、LISTEN/DB/RAW/BAD/ACK 各 1；非空原始报文 626 行（= 接收 625 + 发送 1）全为 JSON |
| 重置统计 | 点「重置统计」：KPI 全部归零（`0 帧`、`非法 0 帧 / 无非法或异常帧`、`序号完整率 — / 尚未收到 telemetry 遥测帧`、`命令时延 — / 暂无 ack`），质量表 `收帧 0 / 收字节 0 B / 丢包率 —`，但 3 台模拟节点仍显示 `在线`、`在线设备 3 / 3 台（会话 0 次 · 掉线 0 次（超时 0））`，`日志 43 条` 不受影响（截图 `step9_reset_stats.png`）——修正了"重置后在线设备被误显示为离线"的问题（`reset()` 保留在线设备的在线标记）；探针 `probe-01` 因重置后没有再发 hello，不再出现在质量表中，直到它再次 hello |
| 其余交互 | 搜索框的清除图标（`clearButtonEnabled`）清空关键字后立即恢复全量；`清空` 清空日志表 / 暂停缓冲 / 详情；表头排序（点击列头升/降序）与选中不随 1 s 刷新丢失（设备集合不变时原位 `dataChanged`）；详情选中在 `selectionChanged` 上刷新（`currentRowChanged` 在鼠标按下时 `hasSelection()` 为假，会读不到选中行）；`db_check.py` 复核主库 `bin/data/monitor.db` 未受影响（3141 行 / 4 设备 / `user_version=2` / `quick_check=ok`） |

界面截图：`docs/screenshots/step9_commlog_overview.png`（通信日志页总览：6 张 KPI 卡片 + 4 台设备质量表 + CMD/ACK 日志行）、
`docs/screenshots/step9_keyword_detail.png`（关键字 `cmd-0001` 筛选 + 发送 CMD 帧详情）、
`docs/screenshots/step9_filter_error.png`（级别=错误 + BAD 条目详情）、
`docs/screenshots/step9_paused.png`（暂停：待显示 136 条）、
`docs/screenshots/step9_resumed.png`（继续：缓冲补入后 624 条）、
`docs/screenshots/step9_exported.png`（导出 665 条成功提示）、
`docs/screenshots/step9_reset_stats.png`（重置统计后仍保持在线）。

## 告警规则与告警中心（步骤8）

### 界面布局（当前）

顶部 `QTabWidget` 增加第二个页签 `告警中心`，顺序为 `实时监控 / 告警中心 / 设备控制 / 历史数据`；未确认告警 > 0 时页签文字变 `告警中心 (N)`，状态栏最左新增告警徽标（未确认红底 `告警 未确认 N · 活动 M`、全部已确认琥珀 `告警 活动 M（均已确认）`、无活动灰底 `告警 无活动 · 已恢复 K`）。

```
┌─ 实时监控 ┬ 告警中心 (1) ┬ 设备控制 ┬ 历史数据 ───────────────────────────────────────────┐
│ 告警中心  本地规则（阈值 + 迟滞）与设备上报 event 双通道 · 确认只标记“已确认”，数值回落或设备 cleared 才恢复    [活动 1][未确认 1][已恢复 3] 累计 4 条│
│ 视图 [活动告警（含已确认）▾]  设备 [全部设备▾]  级别 [全部级别▾]                                   [确认选中] [全部确认]│
│ ┌ 当前生效阈值  未选择具体设备（默认规则）：温度 > 35.0 ℃ · 湿度 > 80.0 % · CO₂ > 1000 ppm ｜ 回差 0.5 ℃ / 2.0 % / 50 ppm（回落到 上限−回差 以下才恢复）│
│ └ 由“设备控制”页 set_threshold 下发，设备 ack 成功后同步 ───────────────────────────────────┘│
│ ┌──────┬────────┬────────┬────────────┬──────┬────────┬────────┬────────┬────────┬──────┬──────┬────────┐│
│ │ 状态  │ 开始    │ 设备    │ 告警        │ 级别  │ 当前值  │ 峰值    │ 阈值    │ 持续    │ 确认  │ 恢复  │ 来源    ││
│ │ 活动  │ 20:55:13│ sim-02 │ 温度超限    │ 警告  │ 36.8 ℃ │ 37.2 ℃ │ 35.0 ℃ │ 27.1 s │ —    │ —    │ 规则判定││
│ │ 已确认│ 20:55:13│ sim-02 │ 温度超限    │ 警告  │ 36.4 ℃ │ 37.2 ℃ │ 35.0 ℃ │ 36.1 s │20:55:49│ —   │ 规则判定││
│ │ 已恢复│ 20:54:08│ hys-01 │ 湿度超限    │ 警告  │ 50.0 % │ 81.5 % │ 80.0 % │ 1.2 s  │ —    │20:54:09│ 设备上报││
│ └──────┴────────┴────────┴────────────┴──────┴────────┴────────┴────────┴────────┴──────┴──────┴────────┘│
└──────────────────────────────────────────────────────────────────────────────────────────────┘
```

- **12 列**（`AlarmTableModel`）：`状态 / 开始 / 设备 / 告警 / 级别 / 当前值 / 峰值 / 阈值 / 持续 / 确认 / 恢复 / 来源`；`告警` 列 Stretch，其余定宽；状态列着色（活动红 `#b91c1c`、已确认琥珀 `#b45309`、已恢复灰 `#6b7280`），级别列 `严重` 红字、`警告` 正文色；活动行的 `持续` 由模型每 500 ms 按"当前时刻 − 开始"刷新；悬停 ToolTip 含编号、设备、级别、状态、来源、开始/确认/恢复时刻、阈值、峰值、采样数、说明；
- **三个胶囊**：`活动 N`（红）/ `未确认 N`（琥珀）/ `已恢复 N`（灰），右侧 `累计 N 条`；与状态栏徽标、页签计数同一数据源（`AlarmManager::countsChanged`）；
- **三组筛选**（`AlarmFilterProxyModel`）：视图 `活动告警（含已确认）/ 仅未确认 / 已恢复 / 全部`；设备（`全部设备` + 见过的设备清单）；级别 `全部级别 / 严重 / 警告`；三者与关系；
- **确认**：`确认选中` 仅当选中行状态为「活动」时可点；`全部确认` 仅当未确认数 > 0 时可点；确认后行原位刷新为「已确认」并写确认时刻，**活动状态不变**（仍计入活动数，不再计入未确认数）；
- **当前生效阈值卡片**：未选具体设备时显示默认规则 35.0 ℃ / 80.0 % / 1000 ppm；选中某设备行时显示该设备当前阈值（含设备控制页下发后同步过来的值）；右侧提示回差与来源；
- **空表**：活动视图下没有告警时表格为空（不占位假行），状态栏显示 `告警 无活动`。

### 规则常量与迟滞判定（`AlarmManager` 静态函数，界面 / 日志 / 文档同源）

| 指标 | 默认上限 | 触发条件 | 恢复条件（迟滞） | 回差 | 严重余量（≥ 上限 + 余量 → 严重） |
|---|---|---|---|---|---|
| 温度 `temp` | 35.0 ℃ | `value > 35.0` | `value ≤ 34.5` | 0.5 ℃ | 3.0 ℃（≥ 38.0 严重） |
| 湿度 `humi` | 80.0 % | `value > 80.0` | `value ≤ 78.0` | 2.0 % | 8.0 %（≥ 88.0 严重） |
| CO₂ `co2` | 1000 ppm | `value > 1000` | `value ≤ 950` | 50 ppm | 300 ppm（≥ 1300 严重） |

- **为什么要迟滞**：温度在 35.0 附近抖动时，若"低于上限即恢复"，34.9 / 35.1 交替会反复建单、刷日志；带回差后必须跌到 `上限 − 回差`（34.5）以下才恢复，`(34.5, 35.0]` 这一带是保持区；
- **严重级别只升不降**：活动期间某帧 `value ≥ 上限 + 余量` 即升为 `Critical`，之后回落不降级（避免在 38.0 附近反复变色）；恢复后再次越限会重新判定级别；
- **只评估 temp / humi / co2**：光照没有阈值；payload 里缺失或非数值的指标跳过（与入库 NULL 语义一致）；
- **阈值来源**：默认 35.0 / 80.0 / 1000；设备控制页对某设备 `set_threshold` 收到 `ack ok` 后调用 `applyThresholds()` 覆盖该设备的本地规则阈值并写日志 `[alarm] 本地规则阈值更新 …`（下一帧遥测即按新阈值 + 同一回差判定）；阈值只保存在内存，**监控端重启后回到默认值**（设备侧阈值也随模拟器重启回到默认）；未下发过阈值的设备始终用默认规则；
- **id 与容量**：编号 `alm-0001` 递增，启动载入历史后按库内最大编号继续；内存与界面最多 2000 条（最新在前），超出从末尾裁剪，若裁到活动告警会同步清掉活动键（之后若再越限按新告警处理）。

### 双通道与去重

| 通道 | 活动键 `m_activeKeys` | 来源 | 触发 | 恢复 |
|---|---|---|---|---|
| 本地规则 | `rule\|设备\|指标` | `rule`（规则判定） | 遥测 `value > 上限` | 遥测 `value ≤ 上限 − 回差` |
| 设备阈值事件 | `dev\|设备\|指标` | `device`（设备上报） | `event event=threshold state=active`（仅当本地规则未建单） | `event event=threshold state=cleared`（只恢复本通道建的告警） |
| 设备通用事件 | `evt\|设备\|事件名` | `device` | `event event=sensor_fault 等 state=active`（标题：`sensor_fault → 传感器故障`，其它事件用事件名） | 同事件 `state=cleared` |

- **去重**：设备侧 `event` 在本设备同指标的规则告警仍活动时到达 → 不建新单，只写 `[alarm] 设备 sim-02 上报 温度 越限与本地规则一致（沿用规则告警，不重复建单）`；因为先遥测后事件，规则告警一定先建单；
- **不误关**：设备 `cleared` 只查找 `dev|` 键，**不会**关闭 `rule|` 建的告警；规则告警只按迟滞自行恢复（若设备阈值被改小/改大，以监控端规则阈值为准）；
- **设备侧独立阈值告警**：本地规则无该指标告警（如规则已恢复或阈值不同）而设备上报 `threshold active` → 独立建单（来源=设备上报），等设备 `cleared` 恢复；
- **通用事件**：`sensor_fault` 等非阈值事件各自独立建单，重复 `active` 只刷新当前值/说明/采样数，不重复建单；`cleared` 恢复对应告警，若当前没有对应活动告警则只写日志 `[alarm] 设备 X 上报事件 … 已恢复，但当前没有对应的活动告警`；
- **离线不删单**：设备离线时活动告警保持跟踪，写 `[alarm] 设备 X 离线（原因），仍有 N 条活动告警保持跟踪（重新上线后按阈值/事件恢复）`；重新上线后由后续遥测/事件恢复；
- 说明：`alarm_id` 全局唯一；同一设备同一指标同一时刻最多一条活动告警（规则与设备阈值各最多一条，且规则优先）。

### 生命周期与落库

```
          遥测越限 / 设备 active 事件                   人工确认（选中行→确认选中 / 全部确认）
   (无) ───────────────────────────────► Active ──────────────────────────────► Acknowledged
                                            │  ▲                                     │
                        遥测 ≤ 上限−回差 /   │  │ 活动期间持续刷新：当前值 / 峰值 /        │ 数值回落 或 设备 cleared
                        设备 cleared 事件    │  │ 阈值 / 级别（只升不降）/ 采样数 / 持续      │ （确认不阻止恢复）
                                            ▼  │                                     ▼
                                         Cleared ◄────────────────────────────────┘
                                            ▲
               监控端重启时：上次遗留的 Active / Acknowledged 一律置为 Cleared
               （恢复时间 = 启动时刻，说明追加“（监控端重启，自动关闭）”）
```

- 状态枚举 `AlarmState{Active, Acknowledged, Cleared}`，级别 `AlarmSeverity{Warning, Critical}`，来源字符串 `rule` / `device`；
- `AlarmRecord` 字段：`alarmId / deviceId / metric / title / source / severity / state / value / peak / threshold / hasValue / hasThreshold / startedMs / updatedMs / ackedMs / endedMs / samples / message`；
- **持久化时机**：触发、确认（含全部确认）、恢复、重启清理都会发 `alarmPersist` → `Storage::saveAlarm()` → DBThread 里 `INSERT OR REPLACE INTO alarms(...)` 覆盖整行（`alarm_id` 主键）；`value` / `threshold` 无值（事件类告警）绑 NULL，并用 `has_value` / `has_threshold` 标记；
- **启动载入**：`StorageWorker::open()` 建表（若不存在）并 `PRAGMA user_version=2`；开库成功后 `Storage::requestAlarms(2000)` → `SELECT … FROM alarms ORDER BY started_ms DESC, alarm_id DESC LIMIT ?` → `alarmsLoaded` → `AlarmManager::loadHistory()`：与本次会话已产生的告警按编号去重合并，按开始时间倒序，续编最大 `alm-N`，并把上次遗留的非 Cleared 告警置为 `Cleared` 后回写库，日志 `[alarm] 历史告警：共 N 条；其中 K 条上次未恢复的活动告警已随监控端重启自动关闭`；
- 告警只写 `alarms` 表，不写 `telemetry` 表；数据库不可用（`SQLite 不可用`）时告警仍在内存与界面工作，只是不落库。

### 步骤8 验证（当前）

```bash
export PATH="/c/Qt/Qt5.12.11/5.12.11/mingw73_64/bin:$PATH"
# ① 可复现假设备 hys-01（先启动 Monitor 默认库；可先删 bin/data/monitor.db 或保留旧库）
./bin/Monitor.exe 9000
python scripts/fake_alarm_device.py 9000 0.8 1.5     # 固定温度序列 + sensor_fault + 设备阈值事件
python scripts/alarm_check.py                        # 读 alarms 表核对（Monitor 运行中也可读）

# ② 模拟器 3 节点：规则告警 + 双通道去重 + 确认 + 阈值联动恢复 + 传感器故障事件
./bin/Simulator.exe --host 127.0.0.1 --port 9000 --nodes 3 --period 1000 --start
#    Monitor 告警中心看活动告警；设备控制页对 sim-02 下发阈值 40.0 ℃ → 规则告警自动恢复
#    Simulator 选中 sim-01 点「传感器故障」→ 严重活动告警；「全部确认」；点「恢复传感器」→ 恢复
#    Simulator 再点一次「传感器故障」保留活动告警，直接关闭 Monitor

# ③ 重启：历史载入 + 遗留活动告警自动关闭
./bin/Monitor.exe 9000
python scripts/alarm_check.py
```

实测记录：

| 检查项 | 结果 |
|---|---|
| 迟滞：不误触发 / 不误恢复 / 不重复触发 | 假设备 `hys-01` 温度序列 `34.6 → 34.8 → 35.2 → 36.3 → 34.8 → 34.6 → 34.5 → 34.2`：34.6/34.8 不触发；35.2 触发 `alm-0001`（规则判定 · 警告 · 阈值 35.0 ℃，说明 `温度 35.2 ℃ > 上限 35.0 ℃（回差 0.5 ℃，≤ 34.5 ℃ 恢复）`）；36.3 刷新峰值；34.8、34.6 落在保持区 `(34.5, 35.0]` 不恢复；34.5 一帧恢复（`峰值 36.3 ℃ · 持续时间 3.2 s · 采样 5`、`温度 34.5 ℃ 已回落到恢复阈值 34.5 ℃ 以下（回差 0.5 ℃），自动恢复`）；34.2 不重复触发 —— 全程仅 1 条温度告警 |
| 设备事件通道（通用） | 1.2 s 后 `sensor_fault active(critical)` → `alm-0002` `hys-01 传感器故障 · 严重 · 来源 设备上报`（当前/峰值/阈值均 `—`）；1.2 s 后 `cleared` → 已恢复，持续 1.2 s |
| 设备阈值通道（独立建单） | `threshold humi=81.5 active`（此刻规则无湿度告警）→ 独立建单 `alm-0003` `湿度超限 · 警告 · 来源 设备上报`，当前 81.5 % / 阈值 80.0 %；`cleared` → 已恢复，说明 `湿度 50.0 % 回落至恢复阈值 78.0 % 以下（设备上报）`；脚本结束后 `alarm_check.py`：3 条全部「已恢复」，采样数 5 / 1 / 1（截图 `step8_alarm_history_hys01.png`） |
| 规则告警 + 双通道去重 | 模拟器 3 节点运行，`sim-02` 温度升过 35.0：`[alarm] 触发 alm-0004 sim-02 温度超限 · 警告 · 来源 规则判定 · 当前 35.1 ℃ > 阈值 35.0 ℃`；紧随其后的设备事件被去重：`[alarm] 设备 sim-02 上报 温度 越限与本地规则一致（沿用规则告警，不重复建单）`，库里仍是 4 条（没有第二条 sim-02 温度告警）；活动期间行内 `当前值/峰值/持续` 持续刷新（36.4→36.8→37.2 ℃，最终采样 58） |
| 告警中心：计数与徽标 | 活动视图 1 行：`活动 / 20:55:13 / sim-02 / 温度超限 / 警告 / 36.8 ℃ / 37.2 ℃ / 35.0 ℃ / 27.1 s / — / — / 规则判定`；胶囊 `活动 1`（红）`未确认 1`（琥珀）`已恢复 3` `累计 4 条`；页签 `告警中心 (1)`；状态栏红徽标 `告警 未确认 1 · 活动 1`（截图 `step8_alarm_active_rule.png`） |
| 确认（确认选中） | 选中该行点「确认选中」：日志 `[alarm] 确认 alm-0004 sim-02 温度超限（操作员已确认；活动告警继续跟踪，数值回落/设备 cleared 才恢复）`；行变 `已确认`（琥珀）、确认 `20:55:49`、状态仍为活动（`活动 1`、`未确认 0`）；页签恢复 `告警中心`；状态栏变琥珀 `告警 活动 1（均已确认）`；`确认选中`/`全部确认` 置灰（截图 `step8_alarm_acked.png`） |
| 阈值下发联动规则恢复 | 设备控制页对 `sim-02` 下发阈值 40.0 ℃ / 80.0 % / 1000 ppm：`[cmd] ack ✓ … 成功 11 ms` → `[alarm] 本地规则阈值更新 sim-02：温度 > 40.0 ℃ · 湿度 > 80.0 % · CO₂ > 1000 ppm（回差 0.5 ℃ / 2.0 % / 50 ppm）`；下一帧 34.8 ℃ `≤ 39.5 ℃` → `[alarm] 恢复 alm-0004 sim-02 温度超限 · 峰值 37.2 ℃ · 持续 57.0 s · 温度 34.8 ℃ 已回落到恢复阈值 39.5 ℃ 以下（回差 0.5 ℃），自动恢复`；`alarm_check.py`：`alm-0004` 已恢复、阈值 40.0 ℃、采样 58（截图 `step8_alarm_recovered_after_threshold.png`：告警中心切「全部」并按 `sim-02` 筛选，阈值卡片显示 `sim-02：温度 > 40.0 ℃ …`）；设备侧随后的 `threshold cleared`（阈值 40）只命中 `dev\|` 键，不重复恢复 |
| 严重告警（设备事件）+ 全部确认 + 恢复 | Simulator 选中 `sim-01` 点「传感器故障」：`[event] sim-01 sensor_fault state=active level=critical · 温度传感器读数异常（故障注入）` → `[alarm] 触发 alm-0005 sim-01 传感器故障 · 严重 · 来源 设备上报`；告警中心活动 1 行（级别 `严重` 红字、来源 `设备上报`），胶囊 `活动 1 / 未确认 1 / 已恢复 4 / 累计 5 条`（截图 `step8_alarm_event_critical.png`）；点「全部确认」→ `[alarm] 确认 alm-0005 …`（20:59:36）、状态栏变琥珀；点「恢复传感器」→ `[event] sim-01 sensor_fault state=cleared level=warning …` → `[alarm] 恢复 alm-0005 sim-01 传感器故障 · 峰值 — · 持续 2 分 03 秒` |
| 筛选（视图 / 级别 / 设备） | 再点一次「传感器故障」得到 `alm-0006`（活动未确认）；视图切 `仅未确认` + 级别切 `严重` → 只剩 `alm-0006`（截图 `step8_alarm_filter_unacked_critical.png`）；视图切 `已恢复` → 5 条历史；设备筛选 `sim-02` → 仅 `alm-0004` |
| 重启：历史保留 + 遗留活动告警自动关闭 | 保留 `alm-0006`（活动未确认）时关闭 Monitor，此时 `alarm_check.py`：告警共 6 条（活动 1 / 已恢复 5），`alm-0006` 状态 `活动`；重启 Monitor 后日志 `[alarm] 历史告警：共 6 条；其中 1 条上次未恢复的活动告警已随监控端重启自动关闭`；`alarm_check.py`：`活动 0 / 已恢复 6`，`alm-0006` 恢复时间 `21:01:41`、说明 `温度传感器读数异常（故障注入）（监控端重启，自动关闭）`；告警中心「全部」6 条全部已恢复、胶囊 `活动 0 / 未确认 0 / 已恢复 6 / 累计 6 条`、页签不带计数、状态栏 `告警 无活动 · 已恢复 6`（截图 `step8_restart_history.png`） |
| 模拟器事件日志格式 | 调试中发现并修复：`NodeSim::evalThresholdEvent` 的日志文案误用 printf 占位符 `%.1f`（`QString::arg` 不识别），会原样打印 `%.1f`；改为 `%2/%3/%4` + `fmtNum()` 后，Simulator 日志为 `sim-02 → event threshold active 31.2 ℃（上限 30 ℃）`、`sim-02 → event threshold cleared 31.9 ℃（恢复阈值 35.5 ℃）`（用临时假监控端下发 `set_threshold` 30 → 36 触发 active/cleared 验证，未入库；截图 `step8_simulator_events.png`） |
| 入库与遥测无影响 | `python scripts/alarm_check.py`：alarms 6 条（活动 0 / 已确认未恢复 0 / 已恢复 6）与界面一致；`python scripts/db_check.py`：`journal_mode=wal  user_version=2  quick_check=ok`，telemetry 3141 行 / 4 台设备（sim-01/02/03 + 假设备 hys-01 的 9 行遥测），NULL 0/0/0/0，序号异常 0 —— 告警与事件均未写入 telemetry 表 |

界面截图：`docs/screenshots/step8_alarm_history_hys01.png`（假设备 hys-01 三条已恢复：规则 + 设备事件 + 设备阈值）、
`docs/screenshots/step8_alarm_active_rule.png`（sim-02 规则告警活动未确认）、
`docs/screenshots/step8_alarm_acked.png`（确认后已确认 / 徽标变琥珀 / 页签计数消失）、
`docs/screenshots/step8_alarm_recovered_after_threshold.png`（下发阈值 40.0 后自动恢复 + 阈值卡片）、
`docs/screenshots/step8_alarm_event_critical.png`（设备上报 `sensor_fault` 严重告警）、
`docs/screenshots/step8_alarm_filter_unacked_critical.png`（视图=仅未确认 + 级别=严重）、
`docs/screenshots/step8_simulator_events.png`（Simulator：传感器故障开关 + threshold active/cleared 日志）、
`docs/screenshots/step8_restart_history.png`（重启后 6 条历史、遗留活动告警自动关闭）。

## 设备控制与命令应答（步骤7）

### 界面布局（当前）

主窗口顶部 `QTabWidget` 增加第三个页签 `设备控制`，顺序为 `实时监控 / 设备控制 / 历史数据`。底部命令记录表与上方下发区同页，截图时不用来回切页；设备表与实时曲线布局未变。

```
┌─ 实时监控 ┬ 设备控制 ┬ 历史数据 ─────────────────────────────────────────────┐
│ 设备控制   命令经 NetThread 下发 · 设备回 ack 后按 cmd_id 配对 · 3 s 未收到 ack 判超时，可点“重试上次”重发   等待 ack：1 条│
│ ┌ 目标设备（跟随“实时监控”页设备表的选中行，也可在此下拉切换）──────────────────────────────────────┐ │
│ │ 设备 [sim-01（在线）▾]  ● 在线 · 对端 127.0.0.1:3463 · 固件 1.0 · 传感器 temp,humi,light,co2   [重试上次] │ │
│ └──────────────────────────────────────────────────────────────────────────────────────────┘ │
│ ┌ 采样周期（set_sample_period）──────────┐ ┌ 告警阈值（set_threshold）──────────────────────────────┐ │
│ │ 下发后设备立即切换 telemetry 上报周期…  │ │ 温度上限 [35.0 ℃]  湿度上限 [80.0 %]  CO₂ 上限 [1000 ppm]    │ │
│ │ [ 500 ms ] [下发周期]                  │ │ 温度/湿度/CO₂ 上限；设备侧允许 …                     [下发阈值] │ │
│ └────────────────────────────────────────┘ └──────────────────────────────────────────────────────┘ │
│ 最近命令  ✓ cmd-0002 sim-01 设置告警阈值 执行成功 · 17 ms · temp_high=35 humi_high=80 co2_high=1000      │
│ 命令记录（最新在上 · 最多 200 条 · 悬停看 cmd_id 与尝试次数 · 橙=等待 ack，绿=成功，红=失败/超时/未发送）        │
│ ┌──────────────┬────────┬────────────┬──────────────────────────────┬────────────┬────────┬─────────┐ │
│ │ 时间          │ 设备   │ 命令       │ 参数                         │ 状态       │ 耗时   │ 说明     │ │
│ │ 17:31:54.331 │ sim-02 │ 设置采样周期│ ms=500                      │ 成功       │ 13 ms  │ 第 2 次尝试… │ │
│ │ 17:31:45.319 │ sim-02 │ 设置采样周期│ ms=500                      │ 超时       │ 3001 ms│ 超过 3000 ms…│ │
│ └──────────────┴────────┴────────────┴──────────────────────────────┴────────────┴────────┴─────────┘ │
└──────────────────────────────────────────────────────────────────────────────────────────────────────┘
```

- **目标设备**：设备控制页的下拉与“实时监控”页设备表的选中行双向语义一致（点表格某行 → 下拉自动切过去）；下拉项实时显示 `（在线）/（离线）`，右侧红/绿字显示 `● 在线 · 对端 · 固件 · 传感器` 或 `○ 离线 · 原因`；
- **两组下发**：`采样周期`（100~10000 ms，步进 100，默认 1000 ms）与 `告警阈值`（温度 0~80 ℃、湿度 20~100 %、CO₂ 400~5000 ppm）；
- **结果条**：显示最近一条命令的完整结论（`已下发 … 等待 ack…` / `✓ … 执行成功 · 12 ms · sample_period_ms=500` / `✗ … 执行失败 · code=2` / `✗ … 超时` / `未下发：设备不在线`），颜色与状态一致；
- **重试上次**：只有最近一条命令已经结束（成功/失败/超时）且不在等待中才可点；错误、超时、未发送后都可一键重发；沿用参数但**分配新的 `cmd_id`**、`attempt+1`，不会把旧命令的迟到 ack 误配给新命令；
- **命令记录表**（`CommandLogModel`，`QAbstractTableModel`）：7 列 `时间（HH:mm:ss.zzz）/ 设备 / 命令 / 参数 / 状态 / 耗时（ms）/ 说明（ack.msg 或失败原因）`；等待 ack 为橙色、成功为绿色、失败/超时/未发送为红色；`attempt > 1` 在说明列标注 `第 N 次尝试 · …`；悬停提示含 `cmd_id`、尝试次数、原始参数 JSON；最新在上，最多保留 200 条；
- 顶部右侧 `等待 ack：N 条 / 空闲` 表示当前挂起命令数（多个命令可同时等待，各自独立超时）。

### 命令规格（`CommandManager::specs` 与 `docs/protocol.md` 同源）

| 命令 `name` | 界面名称 | `params` | 取值范围 | 成功 `ack` 示例 | 失败 |
|---|---|---|---|---|---|
| `set_sample_period` | 设置采样周期 | `{"ms": 500}` | ms 整数 100~10000 | `status:"ok", code:0, msg:"sample_period_ms=500"` | 越界 `code=2` |
| `set_threshold` | 设置告警阈值 | `{"temp_high":35,"humi_high":80,"co2_high":1000}` | 温度 0~80、湿度 20~100、CO₂ 400~5000 | `status:"ok", code:0, msg:"temp_high=35 humi_high=80 co2_high=1000"` | 缺字段/越界 `code=2` |
| 其它 | — | — | — | — | `status:"error", code:1, msg:"未知命令：…"` |

双保险校验：
1. 界面输入控件本身限定范围（`QSpinBox/QDoubleSpinBox`），避免误操作；
2. `CommandManager::validate()` 按上表再校验一次（命令名、必填、数值类型、整数、范围），不通过时**不发帧、不产生记录**，结果条与日志直接显示 `未下发：参数 ms 超出范围 100~10000（当前 50）` 之类；
3. 设备侧（Simulator）收到命令也按同一张表校验，非法时真正回 `ack error code=2` —— 用于验证监控端对失败应答的展示；脚本 `sim_cmd_check.py` 覆盖这一段。

### 下发 → 应答 → 超时 → 重试 流程

```
设备控制页（主线程）                CommandManager（主线程）                 NetThread / DeviceServer
 点“下发周期” ── sendCommand() ──► ① 设备在线? ② validate 参数
                                   ③ 分配 cmd_id=cmd-000N，记录 sentMs
                                   ④ commandQueued / sendRequested
                                          │ 队列连接（跨线程）
                                          ▼
                                   ⑤ DeviceServer::sendCommand()
                                      按 device_id 找当前会话 → makeCmd → session->sendLine()
                                      写 socket 成功 → rawTxLine → 日志 [tx] ip | {cmd JSON}
                                      找不到会话/写失败 → commandSendFailed
 ◄── 设备回 ack ──[rx]──────────   ⑥ ackReceived(cmd_id, device_id, ok, code, msg)
                                   ⑦ handleAck: 必须 cmd_id 在等待表且 device_id 匹配
                                      匹配 → 状态=成功/失败(code) → commandFinished（记录表原位刷新）
                                      不匹配/已超时/设备不符 → lateAck：只写日志“[cmd] 忽略 ack…”，不改任何状态
 ⑧ 超时：QTimer 每 50 ms 扫等待表，now - sentMs ≥ 3000 → 状态=超时（message: 超过 3000 ms 未收到 ack…）
 ⑨ 等待期间设备离线：setDeviceOnline(false) 立即把所有该设备等待中命令置为“未发送：设备离线，命令未确认”，不必等满 3 s
```

- 命令状态枚举 `CommandStatus`：`Pending / Ok / Error / Timeout / Failed`，与 `CommandRecord` 一起在 `types.h` 定义并注册元类型；
- `cmd_id` 由 `CommandManager` 生成 `cmd-0001`、`cmd-0002`…（进程内单调递增）；一条命令对应一个 `cmd_id`，重试换新号；
- 发送是**队列连接**到 NetThread 执行的，UI 线程不做 socket 写操作；`DeviceServer` 里任何 `ack` 都先在 NetThread 解析并校验 `status` 只允许 `ok/error`，非法 status 走 `badFrame`；
- 每次下发/应答/超时都写通信日志：`[cmd] → …`、`[tx] peer | {json}`、`[rx] peer | {ack json}`、`[cmd] ack ✓/✗ …`、`[cmd] 超时指令 …`、`[cmd] 未下发 …`、`[cmd] 忽略 ack（未匹配或已过期）…`；
- 命令与 `ack` 只走网络与内存记录，不写 SQLite `telemetry` 表（表只存遥测）。

### 步骤7 验证（当前）

```bash
export PATH="/c/Qt/Qt5.12.11/5.12.11/mingw73_64/bin:$PATH"
# ① 正常下发 + 超时/重试（真实模拟器）
./bin/Monitor.exe 9000
./bin/Simulator.exe --host 127.0.0.1 --port 9000 --nodes 3 --period 1000 --start
#    Monitor：实时监控页选中 sim-01 → 设备控制页 → 周期调 500 ms → 下发周期 → 再点下发阈值
#    超时/重试：Simulator 选中 sim-02 → 点「忽略下次 cmd」→ Monitor 选中 sim-02 → 下发周期
#    约 1 s 截图（等待 ack），再过 2.5 s（超时），点「重试上次」→ sim-02 正常 ack

# ② 四类异常应答（假设备群；先关掉 Simulator，保持 Monitor 运行）
python scripts/fake_device.py 9000 150
#    Monitor 依次对 t-ok / t-range / t-silent / t-late 下发周期；
#    最后一个再等 1.6 s 让 t-late 的 4.2 s 迟到 ack 到达（应被忽略）
#    设备表离线行（sim-01）上点下发 → 未下发提示

# ③ 设备侧命令校验（假监控端；先关掉 Monitor，启动 Simulator 1 个节点）
./bin/Simulator.exe --host 127.0.0.1 --port 9000 --nodes 1 --period 1000 --start
python scripts/sim_cmd_check.py 9000 13
```

实测记录：

| 检查项 | 结果 |
|---|---|
| 正常下发采样周期 | 对 sim-01 点「下发周期」（界面 500 ms）：日志 `[cmd] → sim-01 set_sample_period(ms=500) cmd_id=cmd-0001`、`[tx] … {"cmd_id":"cmd-0001",…,"params":{"ms":500},…}`、`[cmd] ack ✓ … 成功 12 ms · sample_period_ms=500`；Simulator 节点表 `sim-01 周期 500、收到 ACK 2`，日志 `sim-01 ← cmd[cmd-0001] set_sample_period({"ms":500}) → ack ok: sample_period_ms=500`；之后 sim-01 遥测由 1 Hz 变 2 Hz |
| 正常下发阈值 | 点「下发阈值」（界面 35.0 ℃ / 80.0 % / 1000 ppm）：`cmd-0002` 成功 17 ms，`msg = temp_high=35 humi_high=80 co2_high=1000`；Simulator 日志 `ack ok: temp_high=35 humi_high=80 co2_high=1000`，节点表 `收到 ACK` 继续 +1 |
| 等待 ack 状态 | Simulator 对 sim-02 点「忽略下次 cmd」后，Monitor 对 sim-02 下发周期：结果条橙色 `已下发 [cmd-0003] … 等待 ack…`，顶部 `等待 ack：1 条`，记录表新行 `等待 ack… / 耗时 — / 已发送，等待设备 ack`（约 1 s 截图）。Simulator 日志：`sim-02 ← cmd[cmd-0003] … 故障注入生效，不执行也不回 ack` |
| 3 s 超时 | 继续等到 3 s：记录变红 `超时 / 3001 ms / 超过 3000 ms 未收到 ack（设备可能离线或未处理该命令）`，日志 `[cmd] 超时指令 cmd_id=cmd-0003 …`；顶部回到 `空闲`；「重试上次」按钮变为可点 |
| 重试上次成功 | 点「重试上次」：日志 `[cmd] → sim-02 set_sample_period(ms=500) cmd_id=cmd-0004（第 2 次尝试）` → `ack ✓ … 成功 13 ms · sample_period_ms=500`；记录表新行绿色 `成功 / 13 ms / 第 2 次尝试 · sample_period_ms=500`；原超时行保留 |
| 失败应答（code=2） | 假设备 `t-range` 收到命令后回 `status=error code=2`：Monitor 记录 `失败 (code=2) / 9 ms / ms 超出范围 100~10000（模拟设备拒绝）`（红字），日志 `[cmd] ack ✗ … 失败 code=2 9 ms · …` |
| 沉默设备超时 | `t-silent` 永不回 ack：`超时 / 3050 ms`，日志 `[cmd] 超时指令 cmd_id=cmd-0007 …`，无 `[rx] ack` |
| 迟到 ack 被忽略 | `t-late` 在 4.2 s 后才回 ack：3 s 时先判 `超时 / 3053 ms`；4.2 s 时日志 `[cmd] 忽略 ack（未匹配或已过期）：cmd_id=cmd-0008 来自 t-late status=ok code=0 msg=late ack for set_sample_period`，记录表该行**仍保持超时**、不被“翻绿”，`等待 ack` 计数不变 |
| 离线设备拒绝下发 | 选中已离线的 `sim-01` 点「下发周期」：不产生 `[tx]`、不新增记录行，结果条红字 `未下发：设备 sim-01 不在线`，日志 `[cmd] 未下发：设备 sim-01 不在线`；设备下拉显示 `sim-01（离线）` 与 `○ 离线 · 连接断开` |
| 设备侧命令校验脚本 | `python scripts/sim_cmd_check.py 9000 13`：`c-1` 周期 500 → `ok code=0 sample_period_ms=500` 且末 4 个遥测间隔 `[0.5, 0.5, 0.5, 0.501]`；`c-2` 周期 50 → `error code=2 ms 超出范围 100~10000`；`c-3` 阈值 36.5/85/1200 → `ok code=0 temp_high=36.5 humi_high=85 co2_high=1200`；`c-4` temp_high=99 → `error code=2 temp_high 超出范围 0~80`；`c-5` 未知命令 → `error code=1 未知命令：no_such_cmd`；5 项全部 ✓ |
| ack 不入库 | 本轮测试后 `db_check.py`：`quick_check=ok`，总行数 1773、设备数仍是 3（只有 sim-01/02/03 上报过遥测，t-* 假设备与所有 cmd/ack 均不在 `telemetry` 表）；序号异常 0 |

界面截图：`docs/screenshots/step7_control_success.png`（sim-01 周期 + 阈值两次成功）、
`docs/screenshots/step7_sim_ack.png`（Simulator 侧：sim-01 周期 500、收到 ACK 2、日志回显 cmd_id）、
`docs/screenshots/step7_timeout_pending.png`（等待 ack 状态）、
`docs/screenshots/step7_retry_ok.png`（sim-02 超时 3001 ms + 第 2 次尝试成功 13 ms）、
`docs/screenshots/step7_fake_devices.png`（四类假设备：成功 / 失败 code=2 / 超时 / 迟到忽略）、
`docs/screenshots/step7_offline_reject.png`（离线设备被拒绝下发）。

## 数据持久化与历史查询（步骤6）

### 界面布局（当前）

主窗口顶部改为 `QTabWidget`，两个页签：`实时监控`（步骤5 的面板/设备表/日志原样保留）与 `历史数据`；
标题栏与状态栏右侧显示 SQLite 状态（`… · SQLite OK` / 绿底 `SQLite OK · N 条`；失败时红色 `SQLite 失败`）。

```
┌─ 实时监控 ┬ 历史数据 ──────────────────────────────── 标题：… — Monitor · SQLite OK ─┐
│ 历史数据  数据来自 SQLite（每 500 ms 合批落库）· 最新在前 · 单次最多 5000 条   共 206 条 · 11:42:17 │
│ 设备 [全部设备 ▾] 时间 [最近 15 分钟 ▾] [2026-12-29 11:27:17] 至 [2026-12-29 11:42:17] [查询] [导出 CSV] │
│ ┌──────────┬──────────┬───────┬─────┬─────────┬─────────┬─────────┬─────────┐ │
│ │ 接收时间  │ 设备时间  │ 设备  │ 序号 │ 温度(℃) │ 湿度(%) │ 光照(lx) │ CO₂(ppm)│ │
│ │ 11:41:49.058 │ 11:41:49 │ sim-01 │ 70 │ 21.3  │ 60.4  │ 1186  │ 613   │ │
│ └──────────┴──────────┴───────┴─────┴─────────┴─────────┴─────────┴─────────┘ │
│ SQLite: T:\bin\data\monitor.db ｜ 已入库 206 条                          [SQLite OK · 206 条]│
└──────────────────────────────────────────────────────────────────────────┘
```

**表结构**（`telemetry`，`PRAGMA user_version=1`）：

| 列 | 类型 | 说明 |
|---|---|---|
| `id` | INTEGER PK AUTOINCREMENT | 自增主键；同一毫秒内的多条按 id 稳定排序 |
| `device_id` | TEXT NOT NULL | 设备标识（来自已通过 hello 注册的连接） |
| `seq` | INTEGER NOT NULL | 遥测序号；入库时保持原值，不修正、不去重（异常由步骤2 的检测只记日志，数据原样保留便于复盘） |
| `dev_ts` | INTEGER NOT NULL | 设备上报的 `ts`（秒） |
| `recv_ms` | INTEGER NOT NULL | Monitor 收到该帧的本地时刻（毫秒），筛选与排序都以它为准 |
| `temp / humi / light / co2` | REAL（可 NULL） | 四路指标；**payload 里没有的指标存 NULL**，不补 0（`TelemetryRow::validMask`） |
| `payload` | TEXT NOT NULL | 原始 payload 的紧凑 JSON，含未知字段也原样保留 |

- 索引：`idx_telemetry_dev_recv(device_id, recv_ms)` 覆盖"按设备 + 时间窗"查询；`idx_telemetry_recv(recv_ms)` 覆盖"全部设备 + 时间窗"；
- 打开库时设置 `PRAGMA journal_mode=WAL`（持续写入时外部工具仍可读）、`synchronous=NORMAL`、`busy_timeout=3000`；
- 数据库默认位于 `<exe目录>/data/monitor.db`（`bin/data/monitor.db`），可用 `--db <path>` 指定；目录不存在自动创建。

**写入链路（DBThread + 500 ms 合批）**：

1. `NetThread` 解析出的 `TelemetryRecord` → `MainWindow::onTelemetry()` 先喂 `TelemetryStore`（曲线缓冲）再 `Storage::appendRecord()`；
2. `Storage`（主线程）把记录转成 `TelemetryRow` 放进内存缓冲 `m_pending`；`QTimer` 每 500 ms 或攒够 200 条就触发一次 `flush()`，整批交给 `DBThread`；
3. `StorageWorker::insertBatch()` 在 **同一个事务**里预编译 `INSERT` 循环绑定并提交；任一条失败整批回滚并报错（不会写半批造成"看似丢数据"）；提交后发 `batchWritten(rows, total)` 更新界面计数；
4. 开库期间（`opening`）先到的遥测最多缓存 4000 条，开库成功后立即冲入；开库失败则清空缓冲，`appendRecord` 直接丢弃，界面提示 `SQLite 不可用：…`；
5. 退出时 `Storage::shutdown()` 用 `BlockingQueuedConnection` 把剩余缓冲写完 → `StorageWorker::shutdown()` 关库并 `removeDatabase("monitor_storage")` → 退出 `DBThread`。

**历史查询（异步）**：

- 筛选条件：设备（`全部设备` + 库里出现过的 `device_id`，由 `devicesChanged` 动态补齐）+ 时间范围；
- 时间预设：`最近 5 分钟 / 15 分钟 / 1 小时 / 24 小时 / 全部 / 自定义`；选相对预设时以"现在"为右端点自动填起止 `QDateTimeEdit`；手动改起止时间自动切到"自定义"；改任一条件后 300 ms 防抖自动查询，`查询` 按钮立即重查并按当前时刻重算相对窗口；
- `Storage::queryHistory()` 返回请求号；`HistoryPage` 只认最新请求号的结果（连续改筛选时旧结果回来直接丢弃）；查询期间 `查询` 按钮置灰；
- `StorageWorker` 先 `SELECT COUNT(*)` 再 `SELECT … ORDER BY recv_ms DESC, id DESC LIMIT 5000`；界面显示 `共 N 条` 或 `匹配 N 条 · 仅显示最新 5000 条`；
- 结果装入 `HistoryTableModel`：8 列只读、最新在前、缺失指标显示灰色 `—`、数值列右对齐、悬停任意单元格看原始 payload JSON（接收/设备时间列显示完整日期时间）。

**导出 CSV**：

- `导出 CSV` 打开保存对话框，默认目录 `<exe目录>/data/exports/`，默认文件名 `telemetry_yyyyMMdd_HHmmss.csv`（文件名带时间戳，不覆盖旧文件）；
- 导出的是**当前表格里的结果**（即当前设备 + 时间筛选、最新在前、最多 5000 条），不是全库；
- 编码 UTF-8 **带 BOM**（`QTextStream::setGenerateByteOrderMark(true)`），行尾 CRLF，Excel/WPS 直接双击打开中文表头不乱码；
- 列：`接收时间,设备时间,设备,序号,温度 (℃),湿度 (%),光照 (lx),CO₂ (ppm),原始 payload`；缺失指标留空；payload 含逗号/引号按 CSV 规则加引号、内部引号翻倍；
- 导出成功/失败既更新页面状态（`已导出 70 条 → xxx.csv`）也写通信日志 `[export] 已导出 CSV → <路径>`。

### 步骤6 验证（当前）

```bash
# 终端1：Monitor（默认库 bin/data/monitor.db）
export PATH="/c/Qt/Qt5.12.11/5.12.11/mingw73_64/bin:$PATH"
QT_ASSUME_STDERR_HAS_CONSOLE=1 ./bin/Monitor.exe 9000 > build/mon6.log 2>&1
# 终端2：模拟器 3 节点 1 Hz
./bin/Simulator.exe --host 127.0.0.1 --port 9000 --nodes 3 --period 1000 --start
# 终端3：随时检查库内容（Monitor 运行中也能查，WAL 模式）
python scripts/db_check.py
```

实测记录：

| 检查项 | 结果 |
|---|---|
| 启动建库 | 日志 `[db] SQLite 就绪：T:/bin/data/monitor.db（已有 0 条，0 台设备）`；标题栏/状态栏出现 `SQLite OK`；库中出现 `monitor.db` + `-wal`/`-shm`，`PRAGMA user_version=1`，索引 2 个 |
| 运行中查库（跑 22 s，Monitor 未停） | `db_check.py` 显示 `journal_mode=wal`、`quick_check=ok`、总行数 69 = 3 台 × 23 条，seq 均为 `1..23`、NULL 指标 `0/0/0/0`、序号异常 0；同时日志里有 72 行 `[data]` —— 差 3 条正是还在 500 ms 合批缓冲里未到落库时刻的数据，说明合并写入生效 |
| 优雅关闭不丢尾部数据 | 先关 Simulator 再关 Monitor，日志累计 `[data]` **206** 行，关闭后 `db_check.py` 总行数 **206**（sim-01 70、sim-02 70、sim-03 66），seq 连续、NULL 全 0；sim-03 按人设断线重连，`db_check.py` 识别为 1 次"重启"（seq 1→…→59，重连后 1→7）而不是序号异常 |
| 重启后历史仍在 | 只重启 Monitor（不启动模拟器）：标题/状态栏 `SQLite OK · 206 条`，切到「历史数据」立即显示 `共 206 条`，底部 `SQLite: T:\bin\data\monitor.db ｜ 已入库 206 条`，设备下拉自动带出 `sim-01/sim-02/sim-03` |
| 设备筛选 | 设备下拉选 `sim-02` → 300 ms 后自动重查，状态 `共 70 条`，表格只剩 sim-02（首行 `11:41:49.055  seq=70  temp=38.1`） |
| 时间筛选 | 数据是 11:40:40~11:41:49 产生的；稍后把预设切到 `最近 5 分钟` → `没有符合条件的记录`；切回 `全部` → `共 206 条`（起止框同步为 `2000-01-01 00:00:00` ~ 现在） |
| 导出 CSV | 在 sim-02 筛选（70 条）下点「导出 CSV」→ 保存框默认定位 `T:\bin\data\exports`、文件名 `telemetry_20261229_114247.csv` → 回车保存；文件 9384 字节、前 3 字节 `EF BB BF`、71 行 CRLF（表头 1 + 数据 70）；用 Python 逐行与库里 sim-02 的 70 条比对（时间/四指标/payload）**0 处不一致**；页面状态 `已导出 70 条 → telemetry_20261229_114247.csv`，日志 `[export] 已导出 CSV → …` |
| 打不开库时的降级 | `Monitor.exe 9001 --db Q:/no_such_drive/monitor.db`（盘符不存在，另起 9001 端口实例避免抢端口）：标题 `… · SQLite 失败`，状态栏红色 `SQLite 失败`，日志 `[db] 打开失败：无法创建数据库目录：Q:/no_such_drive`，历史页状态 `SQLite 不可用：无法创建数据库目录：Q:/no_such_drive`，查询/导出按钮禁用、底部显示 0 条；向该实例跑 `session_test.py 9001 normal`，`[online]`/`[data]` 照常输出，实时监控不受存储故障影响 |

界面截图：`docs/screenshots/step6_history_all.png`（全部设备 206 条）、
`docs/screenshots/step6_history_sim02.png`（设备筛选 sim-02 共 70 条）、
`docs/screenshots/step6_export_dialog.png`（保存框默认在 `bin/data/exports`）、
`docs/screenshots/step6_exported.png`（导出成功状态）、
`docs/screenshots/step6_db_failed.png`（数据库打开失败时的降级界面）、
`docs/screenshots/step6_realtime_sqlite.png`（实时页 + 标题栏 SQLite OK + 状态栏 `SQLite OK · 120 条`）。

## 实时监控面板（步骤5）

### 界面布局（步骤5）

主窗口用 `QSplitter` 分成上下两块，下块再左右切分：

```
┌───────────────────────── 实时监控面板（TelemetryPanel） ─────────────────────────┐
│ 实时监控  当前设备：sim-01 ● 在线                        时间窗 [1 分钟 ▾] [暂停曲线] │
│ ┌── 温度 26.0 ℃ ──┐ ┌── 湿度 51.7 % ──┐ ┌── 光照 1162 lx ──┐ ┌── CO₂ 629 ppm ──┐│
│ └─────────────────┘ └────────────────┘ └──────────────────┘ └─────────────────┘│
│ ┌─ 温度(℃) 曲线 ───┐ ┌─ 湿度(%) 曲线 ──┐ ┌─ 光照(lx) 曲线 ──┐ ┌─ CO₂(ppm) 曲线 ─┐│
│ └──────────────────┘ └─────────────────┘ └──────────────────┘ └─────────────────┘│
├───────────── 设备表（8 列，选中行决定上方显示哪台设备） ─────────────┬─ 通信日志 ─┤
└──────────────────────────────────────────────────────────────────────┴──────────┘
```

- **一指标一图**：温度 ~25、光照 ~800，量纲差几十倍，挤在一根 Y 轴上温度会被压成直线，所以 4 路各一张 `QChartView`，各自一根 `QValueAxis`；
- **卡片**：左侧 4 px 指标色条 + 26 px 大数字 + 单位 + 小字"更新 HH:mm:ss · 窗口 min~max"；大数字取最新采样（不受时间窗影响），范围取窗口内部；
- **数值格式化**：温湿度 1 位小数，光照/CO₂ 取整（`metricDecimals` 统一控制）；
- **X 轴**：`QDateTimeAxis` 固定为"当前时刻 − 时间窗 ~ 当前时刻"（滑动窗口）；1 分钟窗显示 `HH:mm:ss`，5/10 分钟窗显示 `HH:mm`；
- **Y 轴**：有数据时按窗口内最值加 12% 余量再取整到 1/2/5×10ⁿ 的"好读"刻度（`niceRange`），无数据时用各指标默认量程（15~40 / 20~90 / 0~1200 / 300~1200）；
- **时间窗**：`1 分钟 / 5 分钟 / 10 分钟` 下拉框，切换后立即重绘并恢复刷新；
- **暂停曲线**：点一下冻结曲线与卡片（坐标轴也停住），窗口日志与后台收数照常；再点恢复，期间数据一次补齐。切换设备或改时间窗会自动恢复刷新；
- **跟随选中行**：设备表 `currentRowChanged` → `MainWindow::onCurrentDeviceChanged` → `TelemetryPanel::setDevice()`，曲线只显示该设备；设备离线时曲线保留最后一次，头部状态变红显示离线原因；
- **刷新节流**：`QTimer` 200 ms 轮询 `TelemetryStore`，不是每条遥测都重绘；`QChart::NoAnimation` + `QLineSeries::replace(QVector<QPointF>)` 整体替换数据点；
- **历史缓冲**：`TelemetryStore` 每设备一条定长序列，最多 1200 点（1 Hz 约 20 分钟，覆盖 10 分钟窗），超出从头部丢弃；缺失或非数值的指标 `valid=false`，曲线跳过该点而不是补 0；
- **线程**：`TelemetryStore` 与面板都在主线程，NetThread 发来的 `telemetryReceived` 经队列连接调用 `addRecord`，面板只读不写。

### 步骤5 验证（保留）

```bash
export PATH="/c/Qt/Qt5.12.11/5.12.11/mingw73_64/bin:$PATH"
./bin/Monitor.exe 9000
./bin/Simulator.exe --host 127.0.0.1 --port 9000 --nodes 3 --period 1000 --start
```

实测记录（3 节点 1 Hz 运行约 5 分钟，期间用鼠标点表格/按钮/下拉框）：

| 操作 | 结果 |
|---|---|
| 设备陆续上线 | 第一台上线自动选中；设备表选中行高亮（浅蓝），面板头部显示 `当前设备：sim-0x ● 在线` |
| 观察 1 分钟窗 | 4 张卡片每秒更新大数字与"更新 HH:mm:ss · 窗口 min~max"，曲线从左向右填充完整窗口；状态栏 `帧 84 ｜ 非法 0` |
| 点击 sim-01 行 | 面板切到 sim-01（温度 23.9 ℃、湿度 55.0 %、光照 1158 lx、CO₂ 624 ppm），曲线与横轴随即重绘 |
| 点击「暂停曲线」 | 按钮变「继续曲线」，卡片停在 `更新 11:33:01`、坐标轴停在 11:33:02；3 秒后再截屏，卡片+曲线区域**逐像素相同**（`ImageChops` 比对通过），而日志继续滚动到 11:33:03、设备离线/在线照常更新 |
| 再点「继续曲线」 | 数据立即补上（温度 22.7 → 21.5），曲线恢复 |
| 时间窗切到 5 分钟 | 横轴变成 11:27~11:32、刻度 `HH:mm`，已积累的 5 分钟数据整段铺开 |
| 暂停期间 sim-03 断线 | 头部状态由 `● 在线` 变 `○ 离线：连接断开`（红字），曲线保持冻结，恢复后 sim-03 重连自动回到 `● 在线` |

界面截图：`docs/screenshots/step5_realtime_1min.png`（1 分钟窗）、
`docs/screenshots/step5_paused.png`（暂停曲线）、`docs/screenshots/step5_window_5min.png`（5 分钟窗）。

### 界面布局（步骤3/4 设备表与日志，保留）

设备表 8 列：`状态（灯+文字）｜设备 ID｜固件｜传感器｜对端地址｜最近序号｜最后活跃｜离线原因`。

- 状态灯用 `Qt::DecorationRole` 画（`QPainter` 生成 16×16 图标，绿=在线 / 灰=离线），文字用 `Qt::ForegroundRole` 上色；
- 每秒最多刷新一次"最后活跃"（注册表对 `deviceUpdated` 节流 1 s，避免 10 Hz 上报时刷爆界面）；
- 点击表头排序：`QSortFilterProxyModel::setSortRole(SortRole)`，状态用 0/1、序号与时间用 `qint64`，避免按文本排序出错；
- 鼠标悬停看提示：状态列显示离线原因、传感器列显示路数与清单、设备 ID 显示首次上线时间；
- 离线设备**保留行**（灰色灯 + 原因），不自动删行，便于演示时看清"刚掉线"和掉线原因；
- 第一台设备上线时自动选中第一行，`MainWindow::currentDeviceId()` 供后续步骤的详情/曲线跟随选中行。

界面验收截图：`docs/screenshots/step3_devices_online.png`（3 台接入，其中 1 台已断开）、
`docs/screenshots/step3_devices_offline.png`（sim-03 心跳超时离线）。

### 步骤3：设备表验证（保留）

```bash
./bin/Monitor.exe 9000
python scripts/table_test.py 9000
```

脚本行为：`sim-01` 全程在线并 1 Hz 上报；`sim-02` 约 4 s 后主动断开；`sim-03` hello 后静默 15 s。
预期设备表三行依次变成：

| 设备 | 状态 | 离线原因 |
|---|---|---|
| sim-01 | 在线（末尾）→ 离线 | 连接断开（脚本结束时） |
| sim-02 | 离线 | 连接断开 |
| sim-03 | 离线 | 心跳超时（12000 ms 内无任何有效报文） |

同时状态栏 `在线 x/y`、右上角 `在线 x / 共 y` 同步变化，日志区给出对应的 `[offline]` 行。

### 步骤2：注册 / 遥测 / 序号异常 / 离线（保留）

```bash
./bin/Monitor.exe 9000
python scripts/session_test.py 9000 normal    # hello + 3 条遥测 + 心跳 + seq 跳变/重复 + 断开
python scripts/session_test.py 9000 noreg     # 未 hello 直接发遥测 → 非法
python scripts/session_test.py 9000 silent    # hello 后静默 15 s → 心跳超时离线 → 心跳恢复
```

预期日志（节选）：

```
[listen] 已监听 0.0.0.0:9000（NetThread），等待设备连接…
→ 设备接入 127.0.0.1:48112（等待 hello 注册）
[rx] 127.0.0.1:48112 | {"type": "hello", "device_id": "py-test-01", ...}
[online] py-test-01  peer=127.0.0.1:48112  fw=1.0  sensors=[temp,humi,light]
[data] py-test-01  seq=1  temp=25.1 humi=48.2 light=320
[warn] 序号跳变 py-test-01：期望 4，实际 7，可能丢失 3 条
[warn] 序号重复 py-test-01：seq=7 重复上报
[offline] py-test-01  原因：连接断开
[offline] py-silent-01  原因：心跳超时（12000 ms 内无任何有效报文）
```

状态栏实时显示：`监听 :9000 ｜ 连接 2 ｜ 在线 1/3 ｜ 帧 12 ｜ 非法 1`。

### 步骤1：原始行验证（保留）

```bash
./bin/Monitor.exe 9000
python scripts/send_test.py                  # 或 python -c 发一条 JSON，见 docs/protocol.md
```

`send_test.py` 先发 `hello` 再发 `telemetry`/`heartbeat`，在步骤2 里会全部通过；它额外发的 2 条非法帧会打印 `[bad]`。

## 协议

见 `docs/protocol.md`。要点：一行一个 JSON，`\n` 分帧，`type` + `device_id` 必填，
`telemetry` 带 `payload`，`cmd`/`ack` 用 `cmd_id` 配对；连接后续报文必须 `device_id` 与 `hello` 一致；
`telemetry.seq` 逐条 +1 用于丢包统计，12 s 无任何有效报文判离线；
`event`（步骤8）用于设备主动上报告警：`event` = `threshold` / `sensor_fault` 等，`state` 只能是 `active` / `cleared`，`level` 缺省按 `warning`，`value` / `threshold` 可选（数值），`metric` = `temp` / `humi` / `co2`，`msg` 为说明文本。
