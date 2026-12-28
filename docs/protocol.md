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

示例：

```json
{"type":"hello","device_id":"sim-01","fw":"1.0","sensors":["temp","humi","light","co2"],"seq":1}
{"type":"telemetry","device_id":"sim-01","seq":128,"ts":1798428095,"payload":{"temp":25.3,"humi":48.2,"light":320,"co2":650}}
{"type":"heartbeat","device_id":"sim-01","seq":129,"ts":1798428100}
{"type":"cmd","cmd_id":"c0007","device_id":"sim-01","name":"set_sample_period","params":{"ms":500},"seq":1}
{"type":"ack","cmd_id":"c0007","device_id":"sim-01","status":"ok","code":0,"msg":"","ts":1798428101}
```

校验规则（由 `common/protocol.cpp` 的 `Protocol::parseLine` 实现）：

- 非 JSON、顶层非对象、缺 `type`/`device_id`、未知 `type` → 非法帧，计入统计并丢弃；
- `telemetry` 必须有 `payload` 对象；`cmd` 必须有 `cmd_id` 与 `name`；`ack` 必须有 `cmd_id` 与 `status`；
- `hello` 若带 `sensors` 必须是数组。

会话与序号约定（由 `DeviceServer` / `DeviceRegistry` 实现）：

- 连接建立后第一条 **必须** 是 `hello`，用 `device_id` 绑定该连接；之后报文里的 `device_id` 必须与绑定的相同，否则丢弃并报错；
- 同一条连接不允许 hello 两个不同的 `device_id`；同一个 `device_id` 的新连接会接管旧连接（旧连接被关闭，日志提示"被新连接替换"）；
- `telemetry` 的 `seq` 从 1 起始、每上报一条 +1，Qt 端据此判断丢包（跳变）/ 重复 / 乱序；`hello`、`heartbeat` 的 `seq` 不参与该统计；
- `heartbeat` 的作用是保活：12 s 内收不到任何有效报文即判离线（`DeviceRegistry::heartbeatTimeoutMs()`），之后再收到有效报文会重新上线；
- 连接断开立即判离线，原因记为"连接断开"。
