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
| 7 | 采样配置下发与 ACK / 超时 | 待做 |
| 8 | 告警规则与告警中心 | 待做 |
| 9 | 通信日志页 + 通信质量统计 | 待做 |
| 10 | Release 打包、README、测试证据、报告与演示视频 | 待做 |

## 目录结构

```
qt_monitor.pro            顶层 subdirs 工程
common/                   设备端与 Qt 端共用代码
  protocol.h / .cpp       NDJSON 消息解析与组包（Protocol::parseLine 等）
  linebuffer.h            字节流 → 行的分帧缓冲（半包/超长/溢出规则），Monitor 与 Simulator 共用
  common.pri              被 Monitor.pro / Simulator.pro include
docs/protocol.md          协议字段、示例、会话与序号约定、入库字段映射
docs/screenshots/         各步骤验收截图（步骤3 设备表、步骤4 联调、步骤5 曲线、步骤6 历史查询）
monitor/                  Qt 监控终端
  Monitor.pro
  main.cpp                命令行参数解析（[端口] [--db 数据库文件]）
  mainwindow.h / .cpp     主窗口：QTabWidget（实时监控 / 历史数据）+ 状态栏 SQLite 状态
  core/types.h            DeviceState / TelemetryRecord / TelemetryRow（跨线程传递的结构体）
  core/deviceregistry.h/.cpp  设备注册表：在线状态、lastSeen、心跳超时、seq 连续性、deviceUpdated 节流刷新
  core/telemetrystore.h/.cpp  遥测历史缓冲：按设备存定长采样（1200 点）+ 指标元信息（名称/单位/颜色/小数位）
  core/storage.h/.cpp     存储门面（主线程）：500 ms 合批缓冲、DBThread 管理、查询请求号、退出冲刷
  db/storageworker.h/.cpp 存储线程对象（DBThread）：独占 QSqlDatabase、建表建索引、批量事务 INSERT、历史 SELECT
  net/devicesession.h/.cpp    一条连接：按 '\n' 分帧（半包/粘包/超长保护）
  net/deviceserver.h/.cpp     QTcpServer + 解析分发 + 转发注册表事件
  model/devicetablemodel.h/.cpp  设备表模型（QAbstractTableModel）：7+1 列、状态灯、排序键、离线原因
  model/historytablemodel.h/.cpp 历史表模型（QAbstractTableModel）：8 列只读、缺失指标显示 —、悬停看 payload
  ui/telemetrypanel.h/.cpp    实时监控面板：4 张数值卡片 + 4 张 QChart 曲线、时间窗、暂停、200 ms 刷新
  ui/historypage.h/.cpp       历史数据页：设备/时间筛选（预设 + 起止时间）、防抖查询、导出 CSV（UTF-8 BOM）
simulator/                设备模拟器（独立子工程，产出 bin/Simulator.exe）
  Simulator.pro
  main.cpp                命令行参数解析（--host/--port/--nodes/--period/--start）
  nodesim.h / .cpp        单个虚拟节点：连接/重连、数据生成、故障注入、cmd→ack
  simwindow.h / .cpp      模拟器窗口：连接参数、节点表、故障注入按钮、日志
scripts/                  验证脚本（不依赖模拟器 GUI）
  send_test.py            步骤1：发原始行
  session_test.py         步骤2：注册/遥测/序号异常/心跳超时
  table_test.py           步骤3：3 台设备在线→断连/心跳超时，验证设备表
  fake_monitor.py         步骤4：假监控端，验证模拟器的 cmd→ack 与周期切换
  db_check.py             步骤6：检查 SQLite 库（总行数/设备/seq 连续性/NULL 指标/末行样例，支持 --json）
bin/                      可执行文件输出目录（已 gitignore）；运行时数据库在 bin/data/monitor.db
```

## 线程与分层

```
主线程（UI）                              NetThread（QThread）
MainWindow  <── queued signals ──  DeviceServer
 ├─ TelemetryStore  (定长历史缓冲)             ├─ QTcpServer
 │    └─ TelemetryPanel (卡片 + 4×QChart)      ├─ DeviceSession × N  (分帧)
 ├─ Storage (存储门面：500 ms 合批缓冲)         └─ DeviceRegistry     (在线状态/心跳扫描/seq)
 │    └─ QVector<TelemetryRow>                      ↑ 解析后的 TelemetryRecord / 事件
 ├─ DeviceTableModel / QSortFilterProxyModel
 ├─ HistoryPage ── HistoryTableModel           DBThread（QThread）
 └─ QPlainTextEdit (通信日志)                  StorageWorker（独占 QSqlDatabase "monitor_storage"）
                                                 ├─ INSERT 批量事务（10 Hz×N 台设备合并写入）
                                                 └─ SELECT 历史查询（COUNT + LIMIT 分页）
                                                       ↓
                                                  SQLite 文件 <exe目录>/data/monitor.db（WAL）
```

- 网络线程里只做"收字节 → 分帧 → 解析 → 更新状态 → 发信号"，不碰任何控件；
- **数据库连接只在 DBThread 里创建和使用**：`QSqlDatabase::addDatabase("QSQLITE", "monitor_storage")` 在 `StorageWorker::open()`（跑在 DBThread）中调用，主线程从不碰 `QSqlDatabase`；跨线程只传结构体与请求号；
- 跨线程的结构体（`DeviceState`、`TelemetryRecord`、`TelemetryRow`、`QVector<TelemetryRow>`）在 `DeviceRegistry`/`DeviceServer`/`Storage`/`StorageWorker` 构造时用 `qRegisterMetaType` 注册；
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
- 其它命令名 → `error, code=1, msg=未知命令：…`。

**故障注入**（按钮作用于表格中选中的节点，都是"下一次上报生效"）：

| 按钮 | 设备端行为 | 监控端应有反应 |
|---|---|---|
| 非法 JSON | 发一行缺右括号的 `telemetry` | `[bad] JSON 解析失败…`，设备仍在线 |
| 半包拆发 | 一帧拆两段写，间隔 300 ms | 拼接后正常 `[data]`，不产生非法帧 |
| 重复 seq | 复用上一个 `telemetry.seq` | `[warn] 序号重复 …` |
| 立即断线 | `abort()` 当前连接 | `[offline] 连接断开`，3 s 后 `[online]` |
| 暂停遥测 | 停发 `telemetry`（心跳照发） | 仍在线，数值不再更新 |
| 暂停心跳 | 停发 `heartbeat` | 12 s 后 `[offline] 心跳超时…`，恢复后自动 `[online]` |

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
`telemetry.seq` 逐条 +1 用于丢包统计，12 s 无任何有效报文判离线。
