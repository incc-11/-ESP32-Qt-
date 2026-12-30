# 通信协议（v1，NDJSON）

一条消息 = 一行 UTF-8 JSON + 结尾 `\n`，TCP 上连续收发。
单帧上限 4096 字节（不含换行符），单连接接收缓冲上限 64 KB。

字段总览：

| 字段 | 类型 | 说明 |
|---|---|---|
| `type` | string | `hello` / `telemetry` / `heartbeat` / `event` / `cmd` / `ack` |
| `device_id` | string | 设备标识，如 `sim-01`；必填 |
| `seq` | int | 报文序号，设备侧自增，用于丢包/重复统计 |
| `ts` | int | Unix 秒级时间戳 |
| `payload` | object | `telemetry` 的传感器数据 |
| `cmd_id` | string | 命令唯一编号，用于 `cmd` 与 `ack` 配对 |
| `name` | string | 命令名，如 `set_sample_period` |
| `params` | object | 命令参数 |
| `status` / `code` / `msg` | string / int / string | `ack` 的执行结果 |
| `event` | string | 设备主动上报的事件名：`threshold`（阈值越限/恢复）、`sensor_fault`（传感器故障）等（步骤8） |
| `state` | string | 事件状态，只能是 `active`（发生）或 `cleared`（恢复） |
| `level` | string | 事件级别：`critical`（严重）/ 缺省或其它值按 `warning`（警告） |
| `metric` | string | 事件相关指标：`temp` / `humi` / `co2`（`threshold` 事件必填） |
| `value` / `threshold` | number | 事件发生时的当前值 / 对应阈值（可选；`sensor_fault` 等事件类可缺省） |

示例：

```json
{"type":"hello","device_id":"sim-01","fw":"1.0","sensors":["temp","humi","light","co2"],"seq":1}
{"type":"telemetry","device_id":"sim-01","seq":128,"ts":1798428095,"payload":{"temp":25.3,"humi":48.2,"light":320,"co2":650}}
{"type":"heartbeat","device_id":"sim-01","seq":129,"ts":1798428100}
{"type":"cmd","cmd_id":"c0007","device_id":"sim-01","name":"set_sample_period","params":{"ms":500},"seq":1}
{"type":"ack","cmd_id":"c0007","device_id":"sim-01","status":"ok","code":0,"msg":"","ts":1798428101}
{"type":"event","device_id":"sim-02","seq":1,"ts":1798428113,"event":"threshold","state":"active","level":"warning","metric":"temp","value":35.1,"threshold":35,"msg":"温度 35.1 ℃ 超过上限 35 ℃（设备上报）"}
{"type":"event","device_id":"sim-01","seq":3,"ts":1798428120,"event":"sensor_fault","state":"active","level":"critical","msg":"温度传感器读数异常（故障注入）"}
```

校验规则（由 `common/protocol.cpp` 的 `Protocol::parseLine` 实现）：

- 非 JSON、顶层非对象、缺 `type`/`device_id`、未知 `type` → 非法帧，计入统计并丢弃；
- `telemetry` 必须有 `payload` 对象；`cmd` 必须有 `cmd_id` 与 `name`；`ack` 必须有 `cmd_id` 与 `status`；
- `hello` 若带 `sensors` 必须是数组；
- （步骤8）`event` 的字段校验由 `DeviceServer` 解析时完成，见下文「设备事件约定」。

会话与序号约定（由 `DeviceServer` / `DeviceRegistry` 实现）：

- 连接建立后第一条 **必须** 是 `hello`，用 `device_id` 绑定该连接；之后报文里的 `device_id` 必须与绑定的相同，否则丢弃并报错；
- 同一条连接不允许 hello 两个不同的 `device_id`；同一个 `device_id` 的新连接会接管旧连接（旧连接被关闭，日志提示"被新连接替换"）；
- `telemetry` 的 `seq` 从 1 起始、每上报一条 +1，Qt 端据此判断丢包（跳变）/ 重复 / 乱序；`hello`、`heartbeat` 的 `seq` 不参与该统计；
- `heartbeat` 的作用是保活：12 s 内收不到任何有效报文即判离线（`DeviceRegistry::heartbeatTimeoutMs()`），之后再收到有效报文会重新上线；
- 连接断开立即判离线，原因记为"连接断开"。

分帧实现（`common/linebuffer.h`）：`LineBuffer` 把字节流切成行，处理半包（无 `\n` 时继续等）、
粘包（一次读到多行）、`\r\n`、单帧超 4096 字节（`tooLong` 标记，由调用方丢弃）与缓冲超 64 KB（清空）。
监控端 `DeviceSession` 与模拟端 `NodeSim` 用的是同一份代码，两边分帧行为一致。

设备侧（`Simulator`）对 `cmd` 的应答约定：

| 命令 `name` | `params` | 成功应答 | 失败应答 |
|---|---|---|---|
| `set_sample_period` | `{"ms": 500}`，范围 100~10000（整数） | `status:"ok", code:0, msg:"sample_period_ms=500"`，并立即切换上报周期 | 越界/非整数 → `status:"error", code:2` |
| `set_threshold` | `{"temp_high": 35, "humi_high": 80, "co2_high": 1000}`；温度 0~80 ℃、湿度 20~100 %、CO₂ 400~5000 ppm | `status:"ok", code:0, msg:"temp_high=35 humi_high=80 co2_high=1000"`，并保存阈值 | 缺字段/非数值/越界 → `status:"error", code:2`，`msg` 指出具体字段 |
| 其它 | — | — | `status:"error", code:1, msg:"未知命令：…"` |

`ack` 的 `code`：0 成功、1 未知命令、2 参数越界（后续步骤新增命令时沿用此约定）。
`ack` 的 `status` 只能是 `ok` 或 `error`；监控端对其它取值按非法帧处理（`[bad]`）。
设备必须把收到的 `cmd_id` 与自身 `device_id` 原样回填到 `ack`，监控端以此配对。

## 命令下发与应答（步骤7，监控端实现约定）

- **命令规格**集中定义在 `CommandManager::specs()`，与上表一致：`set_sample_period(ms 100~10000 整数)`、`set_threshold(temp_high 0~80 / humi_high 20~100 / co2_high 400~5000)`；
- **cmd_id**：监控端生成，格式 `cmd-0001`、`cmd-0002`…（进程内单调递增，不复用）。设备回 `ack` 时必须原样带回；监控端只在 `cmd_id` 位于等待表且 `device_id` 等于目标设备时接受该 `ack`；
- **cmd.seq**：监控端下发 `cmd` 的 `seq` 固定为 `0`（不参与遥测序号统计）；
- **下发前校验**：目标设备必须在线、参数按规格合法，否则不发帧（界面提示 `未下发：…`，日志 `[cmd] 未下发：…`），也不产生命令记录；
- **超时**：发出后 3 s（`CommandManager::timeoutMs()`，检查粒度 50 ms）未收到匹配 `ack` 即判超时；超时记录保留在记录表，可人工"重试上次"；
- **重试**：沿用原参数但分配**新的 `cmd_id`**，`attempt + 1`；因此旧命令的迟到 `ack` 无法匹配新命令，只会被当作过期 `ack` 忽略；
- **过期/不匹配 ack**：`cmd_id` 不存在、已超时或 `device_id` 不符的 `ack` 只写日志 `[cmd] 忽略 ack（未匹配或已过期）：…`，不改变任何命令状态；
- **设备掉线**：等待期间设备离线（连接断开/心跳超时/被新连接替换），该设备上所有等待中的命令立即置为"未发送：设备离线，命令未确认"，不必等满 3 s；
- **不落库**：`cmd` / `ack` 只走网络与内存记录，不写 SQLite `telemetry` 表（该表只存遥测；`db_check.py` 的设备数不包含只做命令测试的假设备）。

## 入库字段映射（步骤6，SQLite）

`telemetry` 消息通过校验后，由 `Storage` 转成 `TelemetryRow` 写入 SQLite 表 `telemetry`：

| 报文/字段 | 表列 | 说明 |
|---|---|---|
| `device_id` | `device_id` | 已通过 hello 绑定的设备标识 |
| `telemetry.seq` | `seq` | 原值入库，不修正、不去重；seq 跳变/重复由 `DeviceRegistry` 检测并写日志 |
| `telemetry.ts` | `dev_ts` | 设备上报的秒级时间戳 |
| 监控端收到时刻 | `recv_ms` | 本地毫秒时间戳，历史筛选/排序以它为准 |
| `payload.temp` | `temp` | 仅当字段存在且为 JSON 数值时写入；缺失/非数值 → NULL |
| `payload.humi` | `humi` | 同上 |
| `payload.light` | `light` | 同上 |
| `payload.co2` | `co2` | 同上 |
| `payload` 整体 | `payload` | 紧凑 JSON 原样保存（含未知字段），用于追溯 |

约定：

- 丢失指标写 `NULL` 而不是 0，查询与导出时能区分"没报"和"报了 0"；
- `heartbeat`、`hello`、`ack` 不入 `telemetry` 表（只有 `telemetry` 落库）；
- 序号异常（跳过/重复/回退）的报文同样入库 —— 异常本身有日志记录，原始数据保持完整便于复盘；
- 设备重连后 `seq` 从 1 重新开始，属于正常"重启"，报表/脚本按"seq 回到 1"识别而不是当作序号异常。

## 设备事件与告警（步骤8）

### `event` 报文约定

设备主动上报"发生了什么"（阈值越限/恢复、传感器故障等），与监控端本地规则（对 `telemetry` 的 temp/humi/co2 按阈值 + 回差判定）共同构成**双通道**告警来源。

| 字段 | 必填 | 取值 / 说明 |
|---|---|---|
| `type` | 是 | `"event"` |
| `device_id` | 是 | 必须已 `hello` 绑定且与连接一致（同其它报文） |
| `seq` | 否 | 事件报文自己的序号，从 1 递增（不参与 `telemetry.seq` 统计）；重连后归零 |
| `ts` | 否 | 设备侧 Unix 秒时间戳；告警的开始/恢复时间以监控端接收时刻（毫秒）为准 |
| `event` | 是 | 事件名：`threshold`（阈值事件）/ `sensor_fault`（传感器故障）/ 其它自定义事件名（原样作为告警标题） |
| `state` | 是 | 只能是 `active`（发生）或 `cleared`（恢复） |
| `level` | 否 | `critical`（严重）/ `warning`（警告）；缺省或其它值一律按 `warning` |
| `metric` | 否 | `temp` / `humi` / `co2`（小写化）；`threshold` 事件必须是三者之一，否则监控端忽略并写日志 `[alarm] 设备 X 上报 threshold 事件但缺少合法 metric，已忽略` |
| `value` | 否 | 事件发生时该指标的数值；只有 JSON 数值才生效（否则视为无值，界面显示 `—`） |
| `threshold` | 否 | 设备侧判定用的阈值；含义同上 |
| `msg` | 否 | 人类可读说明，作为告警行的「说明」文本；缺省时由监控端生成 |

解析校验（`DeviceServer::processFrame` 的 `Event` 分支）：

- 缺 `event`（或为空）→ 非法帧 `event 报文缺少 event 字段`；
- `state` 不是 `active` / `cleared` → 非法帧 `event 的 state 只能是 active/cleared（实际 '…'）`；
- `level` 不为 `critical` → 按 `warning`；
- `value` / `threshold` 不是 JSON 数值 → 忽略该字段（不报非法帧，事件类告警允许没有数值）；
- 通过后 `emit eventReceived(DeviceEvent)`（队列连接回主线程给 `AlarmManager::ingestDeviceEvent`）。

设备侧（Simulator 的 `NodeSim`）如何产生事件：

- **阈值事件 `threshold`**：每次发完 `telemetry` 后，用本地保存的阈值（默认 35 ℃ / 80 % / 1000 ppm，可由 `set_threshold` 修改）和同一套回差评估 temp / humi / co2：
  - 越上限且该指标当前不处于"事件活动态" → 发 `state:"active", level: value ≥ 上限 + 严重余量 ? "critical" : "warning", metric, value, threshold=上限`；
  - 回落到 `≤ 上限 − 回差` → 发 `state:"cleared", level:"warning", metric, value, threshold=上限`；
  - 回差：温度 0.5 ℃ / 湿度 2.0 % / CO₂ 50 ppm；严重余量：温度 3.0 ℃ / 湿度 8.0 % / CO₂ 300 ppm（与监控端规则一致）；
  - **顺序是先 `telemetry` 后 `event`**：监控端先跑本地规则建单，紧随其后的 `active` 事件命中去重；重连后事件序号与三个活动标志复位。
- **`sensor_fault`**：模拟器勾选「传感器故障」立即发 `state:"active", level:"critical", msg:"温度传感器读数异常（故障注入）"`；取消勾选发 `state:"cleared", level:"warning", msg:"温度传感器读数恢复正常（故障注入解除）"`（无 `metric` / `value` / `threshold`，视为整机级事件）；未连接时拒绝发送并回弹按钮。

### 监控端处理约定（`AlarmManager`，主线程）

- **本地规则通道**（`source="rule"`，活动键 `rule|设备|指标`）：每条 `telemetry` 的 temp/humi/co2 与"该设备当前生效阈值"比较：`value > 上限` 建单，`value ≤ 上限 − 回差` 恢复；活动期间每帧刷新当前值/峰值/阈值/采样数/持续时间，`value ≥ 上限 + 严重余量` 时级别升为 `critical`（只升不降）；
- **设备阈值通道**（`source="device"`，活动键 `dev|设备|指标`）：
  - 收到 `threshold active`：若同设备同指标的本地规则告警正在活动 → 不建单，只写日志 `设备 X 上报 <指标> 越限与本地规则一致（沿用规则告警，不重复建单）`（**双通道去重**）；若本通道已有活动告警 → 原位刷新值/峰值/阈值/级别/说明；否则独立建单（标题 `<指标>超限`，来源=设备上报）；
  - 收到 `threshold cleared`：只恢复本通道（`dev|` 键）建的告警；**不影响本地规则告警**（规则告警只按迟滞自行恢复）；值/说明用事件里的 `value` / `msg` 更新；
- **设备通用事件通道**（`source="device"`，活动键 `evt|设备|事件名`）：`sensor_fault` 标题为 `传感器故障`，其它事件用事件名；`active` 建单（已有则刷新，不重复建单），`cleared` 恢复；`cleared` 时没有对应活动告警只写日志 `设备 X 上报事件 <事件> 已恢复，但当前没有对应的活动告警`；
- **确认**：`acknowledge(alarmId)` 只允许 `Active → Acknowledged`，记录 `acked_ms`；确认**不改变活动状态**（仍计入活动数、不再计入未确认数），恢复仍只由数值回落或设备 `cleared` 触发；`acknowledgeAll()` 确认全部未确认的活动告警；已确认/已恢复不可再次确认；
- **阈值同步**：设备控制页对某设备 `set_threshold` 收到 `ack status=ok` 后，`MainWindow::onCommandFinished` 解析 `rec.params` 调 `AlarmManager::applyThresholds(deviceId, temp_high, humi_high, co2_high)`，覆盖该设备的本地规则阈值（仅内存，重启回默认 35.0/80.0/1000.0）；日志 `[alarm] 本地规则阈值更新 <设备>：温度 > … · 湿度 > … · CO₂ > …（回差 …）`；
- **离线**：设备离线不删除活动告警，写日志 `设备 X 离线（原因），仍有 N 条活动告警保持跟踪（重新上线后按阈值/事件恢复）`；
- **容量与编号**：`alm-0001` 递增；内存与界面最多 2000 条（最新在前），超出裁剪最旧；活动告警被裁掉时同步清理活动键。

### 告警入库字段映射（步骤8，SQLite `alarms` 表）

`StorageWorker::open()` 在建 `telemetry` 的同时建 `alarms` 表（`PRAGMA user_version=2`，老库自动补建）；触发 / 确认 / 恢复 / 重启清理时 `Storage::saveAlarm()` 以 `INSERT OR REPLACE` 覆盖整行（`alarm_id` 主键）：

| `alarms` 列 | 类型 | 来源 / 说明 |
|---|---|---|
| `alarm_id` | TEXT PK | `alm-0001` 递增；启动载入后按库内最大编号续编 |
| `device_id` | TEXT | 设备标识（`sim-02` / `hys-01` …） |
| `metric` | TEXT | `temp` / `humi` / `co2`；整机事件（如 `sensor_fault`）为 `device` |
| `title` | TEXT | `温度超限` / `湿度超限` / `CO₂超限` / `传感器故障` / 其它事件名 |
| `source` | TEXT | `rule`（规则判定）/ `device`（设备上报） |
| `severity` | INTEGER | 0 警告（`warning`）/ 1 严重（`critical`） |
| `state` | INTEGER | 0 活动（`Active`）/ 1 已确认（`Acknowledged`）/ 2 已恢复（`Cleared`） |
| `value` | REAL NULL | 最近一次活动帧的当前值；事件类无值时为 NULL |
| `peak` | REAL | 活动期间最大值；事件类无值时为 0 |
| `threshold` | REAL NULL | 判定阈值；事件类无阈值时为 NULL |
| `has_value` / `has_threshold` | INTEGER 0/1 | 区分"值为 0"与"没有值"，NULL 与 0 不混淆 |
| `started_ms` / `updated_ms` / `acked_ms` / `ended_ms` | INTEGER | 毫秒时间戳；未发生（未确认 / 未恢复）为 0 |
| `samples` | INTEGER | 活动期间参与判定的采样帧数（规则告警每帧 +1，事件类建单为 1） |
| `message` | TEXT | 触发原因 / 最近一次设备事件说明 / 恢复原因；重启自动关闭时追加 `（监控端重启，自动关闭）` |

索引：`idx_alarms_started(started_ms DESC)`、`idx_alarms_device(device_id, started_ms DESC)`。

启动载入：`SELECT … FROM alarms ORDER BY started_ms DESC, alarm_id DESC LIMIT 2000` → `AlarmManager::loadHistory()`；载入时**上次遗留的非 `Cleared` 告警**（`Active` / `Acknowledged`，说明上次监控端退出时还没恢复）一律置为 `Cleared`：`ended_ms = 本次启动时刻`、`message` 追加 `（监控端重启，自动关闭）`、回写库，日志 `[alarm] 历史告警：共 N 条；其中 K 条上次未恢复的活动告警已随监控端重启自动关闭`。告警与 `event` 报文均不写入 `telemetry` 表。

## 通信质量统计口径（步骤9，监控端 `QualityStats` 实现约定）

通信质量只统计**本次监控端运行期间**收到的报文与命令交互（纯内存，重启 / 重置统计后归零），不写 SQLite；界面卡片、设备质量表、悬停 ToolTip 与本表同源。

| 统计项 | 口径（输入 → 规则） | 对应报文 / 字段 |
|---|---|---|
| 接收帧 | `Protocol::parseLine` 解析成功的帧（hello / telemetry / heartbeat / event / ack）；设备侧不应上送的 `cmd` 帧只写日志，不计入 | 任意合法帧；字节数 = 原始行长度 + 1（含 `\n`） |
| 发送帧 | 监控端实际写入 socket 且能解析为 `cmd` 的帧（校验失败 / 未下发 / 设备离线即失败的不计） | `cmd`（`bytes` 含 `\n`） |
| 非法 · 异常帧 | 传输层坏帧（单帧 > 4096 字节 / 缓冲 > 64 KB） + 协议校验失败（非 JSON、缺字段、非法 `type` / `status` / `state`、`device_id` 与绑定不符等 `badFrame`）；hello 绑定前到达的坏帧只计总数、不归属设备 | 任意非法报文 / 超长帧 |
| 会话 | 每收到一次该设备的 `hello` 记 1 个会话 | `hello` |
| 重连 | `max(0, 会话数 − 1)` | — |
| 序号丢失 | 同一会话内 `telemetry.seq` 向前跳变时缺少的条数：`gap = seq − lastSeq − 1`；**`hello` 把 `lastSeq` 复位为 −1**，新会话从 1 递增不判丢包（与入库约定"重连后 seq 从 1 属正常重启"一致） | `telemetry.seq` |
| 重复 | 同一会话内 `seq == lastSeq`，每次记 1；不回退 `lastSeq` | `telemetry.seq` |
| 乱序 | 同一会话内 `seq < lastSeq` 且非重复，每次记 1；不回退 `lastSeq` | `telemetry.seq` |
| 丢包率 / 完整率 | 丢包率 = `丢失 / (收到 telemetry + 丢失)`；完整率 = `1 − 丢包率`；心跳 / 事件 / hello 不参与 | `telemetry.seq` |
| 掉线 / 超时掉线 | 在线 → 离线迁移各计 1 次（重复离线事件不多计）；离线原因为「心跳超时」的另计超时掉线（`DeviceRegistry` 12 s 超时判离线） | 连接断开 / 心跳超时 / 被新连接替换 |
| 命令往返时延 | 命令发出到收到匹配 `ack`（`cmd_id + device_id` 配对成功）的毫秒差；`status=ok` 与 `status=error` 均计；超时、未送达、过期 / 迟到 `ack` 不计；同时记最近与最大值，平均值在界面按累计 / 次数计算 | `cmd.cmd_id` → `ack.cmd_id` |
| 收发速率 | 5 s 滑动窗口平均（帧/s 与 字节/s，字节含 `\n`）；窗口未满 5 s 时按实际运行时长折算、最少按 1 s | 每条接收帧 / 每条发送命令帧 |
| 在线设备 | 在线数 / 已登记设备数（在质量统计中出现过会话或帧的设备） | — |

说明：

- 序号异常只影响质量计数，不丢弃、不改写报文：`telemetry` 仍按原值入库并进入实时曲线（见「入库字段映射」）；`[warn] 序号重复 …`、序号跳变提示仍由 `DeviceRegistry` 写入日志；
- 坏帧归属：`MainWindow` 维护 `peer(ip:port) → device_id` 映射（`onDeviceOnline` 插入，`onPeerDisconnected` 移除），`onBadFrame` 据此把异常帧计入对应设备；同一帧只计一次（协议层解析失败先记 RAW 日志，随后统一由 `badFrame` 计入异常帧总数，不在两处重复累加）；
- 通信质量统计不依赖日志表：日志表是环形缓冲（上限 5000 条）且可暂停 / 清空 / 筛选，质量数字始终按收到的每一帧累计。
