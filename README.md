# ESP32 多传感器采集与 Qt 实时监控终端

《Qt 应用程序开发》课程设计（2026 秋季）—— 题目 13：ESP32 多传感器采集与 Qt 实时监控终端。

- `Monitor.exe`：Qt 桌面监控终端（本课程设计核心交付物）
- `Simulator.exe`：设备模拟器，扮演多个虚拟 ESP32 节点（步骤 4 加入，与真实 ESP32 使用同一协议）

## 当前进度

| 步骤 | 内容 | 状态 |
|---|---|---|
| 1 | subdirs 工程骨架 + 公共协议 `common/protocol` + Monitor 监听并打印收到的行 | ✅ 已完成 |
| 2 | NetThread 接入（分帧→解析→结构化）+ 设备注册表 + 心跳超时判离线 | ✅ 已完成 |
| 3 | 首页设备列表（Model/View + 排序 + 状态灯 + 离线原因） | ✅ 已完成 |
| 4 | 设备模拟器 Simulator | 待做 |
| 5 | 实时数值卡片 + Qt Charts 曲线 | 待做 |
| 6 | SQLite 入库 + 历史查询 + 导出 CSV | 待做 |
| 7 | 采样配置下发与 ACK / 超时 | 待做 |
| 8 | 告警规则与告警中心 | 待做 |
| 9 | 通信日志页 + 通信质量统计 | 待做 |
| 10 | Release 打包、README、测试证据、报告与演示视频 | 待做 |

## 目录结构

```
qt_monitor.pro            顶层 subdirs 工程
common/                   设备端与 Qt 端共用代码
  protocol.h / .cpp       NDJSON 消息解析与组包（Protocol::parseLine 等）
  common.pri              被 Monitor.pro / Simulator.pro include
docs/protocol.md          协议字段、示例、会话与序号约定
docs/screenshots/         各步骤验收截图（步骤3：设备表在线/离线两张）
monitor/                  Qt 监控终端
  Monitor.pro
  main.cpp
  mainwindow.h / .cpp     主窗口：上=设备表（QTableView + 代理排序），下=通信日志
  core/types.h            DeviceState / TelemetryRecord（跨线程传递的结构体）
  core/deviceregistry.h/.cpp  设备注册表：在线状态、lastSeen、心跳超时、seq 连续性、deviceUpdated 节流刷新
  net/devicesession.h/.cpp    一条连接：按 '\n' 分帧（半包/粘包/超长保护）
  net/deviceserver.h/.cpp     QTcpServer + 解析分发 + 转发注册表事件
  model/devicetablemodel.h/.cpp  设备表模型（QAbstractTableModel）：7+1 列、状态灯、排序键、离线原因
scripts/                  不用模拟器时的验证脚本
  send_test.py            步骤1：发原始行
  session_test.py         步骤2：注册/遥测/序号异常/心跳超时
  table_test.py           步骤3：3 台设备在线→断连/心跳超时，验证设备表
bin/                      可执行文件输出目录（已 gitignore）
```

## 线程与分层

```
主线程（UI）                     NetThread（QThread）
MainWindow  <── queued signals ──  DeviceServer
 ├─ DeviceTableModel (QAbstractTableModel)     ├─ QTcpServer
 ├─ QSortFilterProxyModel (排序/排序键)         ├─ DeviceSession × N  (分帧)
 ├─ QTableView (设备表)                         └─ DeviceRegistry     (在线状态/心跳扫描/seq)
 └─ QPlainTextEdit (通信日志)                        ↑ 解析后的 TelemetryRecord / 事件
```

- 网络线程里只做"收字节 → 分帧 → 解析 → 更新状态 → 发信号"，不碰任何控件；
- 跨线程的结构体（`DeviceState`、`TelemetryRecord`）在 `DeviceRegistry`/`DeviceServer` 构造时用 `qRegisterMetaType` 注册；
- 退出时 `MainWindow` 用 `BlockingQueuedConnection` 调 `DeviceServer::shutdown()`，再 `quit()/wait()` 回收线程。

## 构建环境

- Qt 5.12.11（MinGW 7.3.0 64-bit），Qt Creator 或命令行
- 模块：`core gui widgets network`（后续步骤会加 `sql charts`，可选 `serialport`）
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

### 界面布局（步骤3）

窗口上下分为两块（`QSplitter`，可拖动）：上面是**设备表**，下面是**通信日志**（步骤2 的日志保留，方便对照原始报文）。

设备表 8 列：`状态（灯+文字）｜设备 ID｜固件｜传感器｜对端地址｜最近序号｜最后活跃｜离线原因`。

- 状态灯用 `Qt::DecorationRole` 画（`QPainter` 生成 16×16 图标，绿=在线 / 灰=离线），文字用 `Qt::ForegroundRole` 上色；
- 每秒最多刷新一次"最后活跃"（注册表对 `deviceUpdated` 节流 1 s，避免 10 Hz 上报时刷爆界面）；
- 点击表头排序：`QSortFilterProxyModel::setSortRole(SortRole)`，状态用 0/1、序号与时间用 `qint64`，避免按文本排序出错；
- 鼠标悬停看提示：状态列显示离线原因、传感器列显示路数与清单、设备 ID 显示首次上线时间；
- 离线设备**保留行**（灰色灯 + 原因），不自动删行，便于演示时看清"刚掉线"和掉线原因；
- 第一台设备上线时自动选中第一行，`MainWindow::currentDeviceId()` 供后续步骤的详情/曲线跟随选中行。

界面验收截图：`docs/screenshots/step3_devices_online.png`（3 台接入，其中 1 台已断开）、
`docs/screenshots/step3_devices_offline.png`（sim-03 心跳超时离线）。

### 步骤3：设备表验证（当前）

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
