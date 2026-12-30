# ESP32-S3 实板接入（固件端，`firmware/esp32`）

对应板卡：**LCDWiki 2.8inch ESP32-S3 Display（ES3C28P，标签 FBBA0125002）**——ESP32-S3 N16R8（16 MB Flash + 8 MB OPI PSRAM）、2.8" 240×320 IPS ILI9341（4 线 SPI）、FT6336G 电容触摸、2.4 GHz Wi-Fi、Type-C、TF 卡座、扬声器座。

固件用 **PlatformIO + Arduino 框架** 编写，作为真实设备接入现有 `Monitor.exe`：**监控端零代码改动**，设备连上后自动出现在设备表 / 曲线 / 历史 / 控制 / 告警 / 通信质量里。

> 当前状态：**`pio run` 编译通过（RAM 15.1% / Flash 32.3%，huge_app 分区）**；板子尚未接电脑，**上板烧录与联调待做**（见文末验收清单）。

## 数据链路

```
ESP32-S3 开发板（固件）                         电脑 Monitor.exe（现有）
  Wi-Fi STA → 手机 2.4G 热点                 监听 0.0.0.0:9000（DeviceServer）
  TCP 客户端（WiFiClient）  ── telemetry / heartbeat / ack ──▶  设备表 / 曲线 / SQLite
  hello（device_id=esp32-01）◀── cmd（set_sample_period / set_threshold）──  设备控制页
                             ── event（threshold active/cleared）─▶  告警中心
```

- 协议与 `docs/protocol.md` 完全一致：一行一个 UTF-8 JSON + `\n`，单帧 ≤ 4096 字节；`hello` 必须是连接后第一帧；`telemetry.seq` 每次连接从 1 递增；`heartbeat` 每 5 s 一次（监控端 12 s 无有效帧判离线）；TCP 断开/连接失败 3 s 重连；Wi-Fi 掉线 10 s 重试。
- 设备端处理 `set_sample_period`（100~10000 的整数，成功 `ack` 后**真正**切换上报周期）、`set_threshold`（0~80 ℃ / 20~100 % / 400~5000 ppm），未知命令 `code=1`、参数越界/非法 `code=2`，与 `Simulator` 的 `NodeSim` 逐项对齐；每次 `telemetry` 之后按阈值 + 回差评估并上报 `threshold` 事件（严重余量 3 ℃ / 8 % / 300 ppm，回差 0.5 ℃ / 2 % / 50 ppm），供步骤 8 的双通道去重演示。

## 传感器数据说明（重要）

这块板**没有**温湿度 / 光照 / CO₂ 传感器，用户也确认暂时没有传感器模块。因此：

- `hello.sensors` 仍声明 `["temp","humi","light","co2"]`，四个指标的值由固件按与 `Simulator` 的 `NodeSim`（`sim-01` 人设：24 ℃ 基线 ±2 ℃ 正弦、湿度 55 % 反向跟随、光照按本地时间昼夜曲线、CO₂ 600 ppm 随机游走）**相同的算法在板子上实时生成**；
- 网络协议、重连、命令应答、阈值事件、屏幕显示都是**真实运行**的；只有"传感器读数"是模拟的；
- 屏幕页脚固定显示 `local UI | sensor feed: simulated`，源码里 `UiState::simulated` 也标了 `true`，报告/答辩时请如实说明；
- 以后接了实体传感器（DHT11/SHT30、BH1750、MH-Z19C 等），只需替换 `stepData()` 里的读数来源并把 `simulated` 置 `false`，协议与界面不用动。

## 引脚占用（来自《引脚资料.docx》/ LCDWiki Wiki）

| 外设 | 信号 | ESP32-S3 引脚 | 固件是否使用 |
|---|---|---|---|
| LCD（ILI9341，SPI） | CS / DC / SCK / MOSI / MISO | GPIO10 / 46 / 12 / 11 / 13 | ✅ TFT_eSPI |
| LCD | RST | EN（与主控复位共用） | 不单独驱动（`TFT_RST=-1`） |
| LCD | BL 背光 | GPIO45（高电平点亮） | ✅ |
| 电容触摸（FT6336G，I2C） | SDA / SCL / RST / INT | GPIO16 / 15 / 18 / 17 | ❌ 未用（留作后续加触摸翻页） |
| RGB 灯（WS2812） | RGB | GPIO42 | ❌ |
| SD 卡（SDIO） | CLK/CMD/D0~D3 | GPIO38 / 40 / 39、41、48、47 | ❌ |
| 音频 | EN/MCK/BCK/DOUT/LRCK/DIN | GPIO1 / 4 / 5 / 8 / 7 / 6 | ❌ |
| UART0 | TX0 / RX0 | GPIO43 / 44 | ✅ 调试日志（同时写 USB CDC） |
| USB | D- / D+ | GPIO19 / 20 | ✅ 原生 USB CDC 日志与下载 |
| 电池检测 | BAT_ADC | GPIO9 | ❌ |
| 按键 | BOOT / RESET | GPIO0 / EN | 仅下载用 |
| 扩展口 | — | GPIO2 / 3 / 14 / 21 | ❌ 空闲，留给以后的外接传感器 |

扩展座：GPIO 扩展座（2/3/14/21）、I2C 扩展座（与触摸共用 16/15）、串口座（43/44）、喇叭座、电池座。所有 GPIO 为 3.3 V 电平。

## 配置（`include/config.h`）

`config.h` 已加入 `.gitignore`，仓库里只提交 `config.example.h`：

```cpp
#define WIFI_SSID "your-hotspot-ssid"      // 手机热点名（必须 2.4 GHz）
#define WIFI_PASS "your-hotspot-password"
#define SERVER_HOST "192.168.43.100"       // 电脑在热点下的 IPv4
#define SERVER_PORT 9000
#define DEVICE_ID "esp32-01"
#define FW_VERSION "1.0"
#define DEFAULT_PERIOD_MS 1000
```

```bash
cp firmware/esp32/include/config.example.h firmware/esp32/include/config.h
# 再编辑 config.h
```

热点网段参考：Android 热点电脑常见 `192.168.43.x`；iPhone 热点 `172.20.10.x`；Windows 移动热点 `192.168.137.1`。在电脑上 `ipconfig` 看对应无线网卡的 IPv4 地址填入 `SERVER_HOST`。

## 构建、烧录、看日志

本机已安装 PlatformIO Core 6.2.0（`python -m platformio`），ESP32 平台/工具链在 `C:\pio`（因中文用户名会让链接器找不到 `esp32s3.peripherals.ld`，已设置用户环境变量 `PLATFORMIO_CORE_DIR=C:\pio`；换机器时保证核心目录与工程路径为纯英文，或 `subst` 映射盘符）。

```bash
python -m platformio run -d firmware/esp32                 # 编译
python -m platformio run -d firmware/esp32 -t upload       # 烧录（板子用 Type-C 数据线接电脑）
python -m platformio device monitor -d firmware/esp32 -b 115200   # 串口日志
```

已解析版本：`platform = espressif32 9.0.0`、`framework-arduinoespressif32 4.40000.0`（Arduino core 3.x）、`TFT_eSPI 2.5.43`、`ArduinoJson 6.21.6`。烧录口是 ESP32-S3 原生 USB（GPIO19/20），如自动下载不生效：按住 **BOOT**（GPIO0）→ 点按 **RESET** → 松开 BOOT 再松开 RESET，然后重新 upload。

**首次编译的坑**：中文用户名导致 `C:\Users\廖沅恒\.platformio` 下的链接脚本路径乱码，链接报 `cannot open linker script file esp32s3.peripherals.ld`；把核心目录移到 `C:\pio` 并设置 `PLATFORMIO_CORE_DIR` 后解决。改完核心路径后旧 `.pio` 目录内库缓存哈希变化，SCons 清理旧目录时可能卡住（沙箱批量删除拦截），直接删/移走 `firmware/esp32/.pio` 重新构建即可（首次约 1 分钟，增量约 30 s）。

编译结果（当前 HEAD）：

| 项 | 数值 |
|---|---|
| `firmware.bin` | 1,028,352 字节 |
| Flash（app 分区 3 MB） | 1,017,360 字节，32.3% |
| RAM | 49,536 字节，15.1% |
| 编译警告 | 仅 1 条提示（找不到 `config.h`，使用示例占位）与 ESP32 core 头文件自带的 `-Warray-bounds` |

## 本地显示界面（240×320 竖屏）

`display.cpp` 用 TFT_eSPI 内建字体（ASCII 文案，不占中文字库）：

```
┌────────────────────────────────────┐
│ ESP32-S3 NODE              esp32-01│  标题 / 设备 ID
├────────────────────────────────────┤
│ WiFi 192.168.43.100      TCP ON    │  Wi-Fi+IP（未连上显示 connecting..）/ TCP 状态
│ ┌──────────────┐ ┌──────────────┐  │
│ │ TEMP       C │ │ HUMI       % │  │  标签 + 单位
│ │ 24.3         │ │ 48.2         │  │  大号数值（超阈值变红）
│ │ lim 35       │ │ lim 80       │  │  lim 阈值 / OVER 超限
│ └──────────────┘ └──────────────┘  │
│ ┌──────────────┐ ┌──────────────┐  │
│ │ LIGHT     lx │ │ CO2      ppm │  │
│ │ 620          │ │ 612          │  │
│ │ ambient      │ │ lim 1000     │  │
│ └──────────────┘ └──────────────┘  │
├────────────────────────────────────┤
│ seq 123  period 1000ms  ack 2      │  序号 / 周期 / 成功 ack 数
│ ALM T>35C H>80% CO2>1000           │  当前生效阈值
│ peer 192.168.43.100:9000  rssi -52 │  目标主机 + Wi-Fi 信号
│ local UI | sensor feed: simulated  │  数据来源说明
└────────────────────────────────────┘
```

- 200 ms 刷新一次，但只重绘**内容发生变化**的文本区域（字符串缓存比较），避免整屏闪烁；
- 状态变化即时反映：`WiFi connecting..`（未连热点/配置仍是占位符）→ `WiFi <ip>`；`TCP --` → `TCP ON`；
- 背光由 TFT_eSPI 在 `tft.init()` 时按 `TFT_BL=45` 拉高点亮；若屏幕无显示先检查背光与位号（见排查）。

## 手机热点 + 电脑设置步骤

1. 手机开 **2.4 GHz** 热点（部分手机可分别设置 2.4G/5G，ESP32-S3 不支持 5G），电脑连同一热点；
2. 电脑 `ipconfig` 找到该无线网卡的 IPv4，填进 `config.h` 的 `SERVER_HOST`；填好热点名/密码；
3. 先启动 `bin/Monitor.exe 9000`，Windows 防火墙弹窗选「允许访问」（或手动放行 TCP 9000 入站，专用网络即可）；
4. 板子用 Type-C 接电脑，`pio run -t upload` 烧录（首次编译前已生成 `firmware.bin`）；
5. 串口日志应依次出现 `[wifi] connected ...`、`[tcp] connecting ...`、`[tcp] connected`、`[tcp] hello sent`；屏幕右上出现 `esp32-01`、`WiFi <ip>`、`TCP ON`；
6. Monitor 设备表出现 `esp32-01`（在线、固件 `1.0`、传感器 `temp,humi,light,co2`），实时监控页四路曲线开始滚动，历史入库正常。

## 上板后验收清单（待做）

- [ ] `pio run -t upload` 成功，串口能打印 `[boot] ESP32-S3 node esp32-01 fw=1.0`
- [ ] 屏幕点亮并显示标题 / 四张卡片 / 页脚；数值与 Monitor 卡片一致
- [ ] Monitor 设备表出现 `esp32-01` 在线，拔掉热点后 12 s 内判离线（心跳超时），恢复后自动重连且 `seq` 从 1 重新开始
- [ ] 设备控制页对 `esp32-01` 改采样周期为 500 ms：ack 成功 `sample_period_ms=500`，曲线点距变密，屏幕 `period 500ms`
- [ ] 下发阈值（如 `temp_high=23`）：屏幕 TEMP 卡片变红显示 `OVER 23`，越限时告警中心出现规则告警 + 设备 `threshold active` 事件（去重），回落后 `cleared`
- [ ] 通信日志页出现 `esp32-01` 的 HELLO / TELEMETRY / HEARTBEAT / ACK 行与质量统计（丢包率 0、命令时延有值）
- [ ] 非法命令 / 越界参数（可在设备控制页输 99999 之类）收到 `code=2` 的 error ack

## 排查

| 现象 | 处理 |
|---|---|
| 屏幕全黑 | 确认板子是 2.8" ILI9341（ES3C28P）；`TFT_BL=45` 背光高电平；确认烧录的是本固件；检查 `platformio.ini` 的 LCD 引脚 |
| 屏幕亮但花屏/偏移 | 个别批次是 ST7789 而非 ILI9341；把 `platformio.ini` 里 `-DILI9341_DRIVER=1` 改成 `-DST7789_DRIVER=1` 重试 |
| 串口无日志 | 同时接了 Type-C（USB CDC）与 4P 串口座（UART0 43/44）；换能传数据的 Type-C 线；按 BOOT+RESET 进下载模式重烧 |
| 屏幕一直 `WiFi connecting..` | 没建 `config.h`（仍用占位符）或热点是 5 GHz / 密码错 |
| WiFi 已连但一直 `TCP --` | `SERVER_HOST` 不是电脑在热点下的 IP；Monitor 未启动或端口不是 9000；Windows 防火墙拦截入站 9000 |
| Monitor 显示离线 | 板子与电脑不在同一热点网段（手机热点一般无 AP 隔离），或检查串口 `[tcp] connected` |
| 曲线正常但告警不触发 | 模拟温度 24±2 ℃ 很少越过默认 35 ℃；可下发 `set_threshold` 把 `temp_high` 降到 23 观察超限 |

## 相关文件

```
firmware/esp32/
  platformio.ini          板卡、分区、库依赖、TFT_eSPI 引脚与驱动编译宏
  include/config.example.h  热点 / 电脑 IP / 设备 ID 配置示例（复制为 config.h）
  src/main.cpp            Wi-Fi + TCP NDJSON 客户端、模拟数据、cmd/ack、threshold 事件
  src/display.h/.cpp      TFT_eSPI 本地显示界面
```
