# ESP32 多传感器采集与 Qt 实时监控终端

《Qt 应用程序开发》课程设计（2026 秋季）—— 题目 13：ESP32 多传感器采集与 Qt 实时监控终端。

- `Monitor.exe`：Qt 桌面监控终端（本课程设计核心交付物）
- `Simulator.exe`：设备模拟器，扮演多个虚拟 ESP32 节点（步骤 4 加入，与真实 ESP32 使用同一协议）

## 当前进度

| 步骤 | 内容 | 状态 |
|---|---|---|
| 1 | subdirs 工程骨架 + 公共协议 `common/protocol` + Monitor 监听并打印收到的行 | ✅ 已完成 |
| 2 | 分帧解析（NetThread）+ 设备注册与心跳超时 | 待做 |
| 3 | 首页设备列表（Model/View） | 待做 |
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
docs/protocol.md          协议字段与示例
monitor/                  Qt 监控终端
  Monitor.pro
  main.cpp
  mainwindow.h / .cpp     步骤1：监听 + qDebug 打印
  net/tcplinereceiver.h/.cpp   最小 TCP 行接收器（按 '\n' 分帧）
scripts/send_test.py     不用模拟器时的验证脚本
bin/                      可执行文件输出目录（已 gitignore）
```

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

## 运行步骤1 验证

1. 启动监听（默认端口 9000，可传参改端口）：

   ```bash
   ./bin/Monitor.exe 9000
   ```

   窗口日志区出现 `✓ 已监听 0.0.0.0:9000，等待设备连接…`（同时 qDebug 输出 `[listen] ...`）。

2. 另开一个终端，用 `python -c` 发一条 JSON（三个传感器的一条遥测）：

   ```bash
   python -c "
   import socket, json, time
   s = socket.create_connection(('127.0.0.1', 9000))
   msg = {'type':'telemetry','device_id':'py-test-01','seq':2,'ts':int(time.time()),'payload':{'temp':25.3,'humi':48.2,'light':320}}
   s.sendall((json.dumps(msg) + '\n').encode())
   time.sleep(0.3); s.close()
   "
   ```

   或一次发 3 条合法 + 2 条非法报文：`python scripts/send_test.py`

3. Monitor 应输出（qDebug，窗口内同样显示）：

   ```
   [conn] 设备接入 127.0.0.1:28479
   [rx] 127.0.0.1:28479 | {"type": "telemetry", "device_id": "py-test-01", ...}
        [ok] type=telemetry device_id=py-test-01 seq=2
   [conn] 设备断开 127.0.0.1:28479
   ```

   非法帧会打印 `[bad] telemetry 缺少 payload 对象`、`[bad] JSON 解析失败：...`，并计入状态栏的"非法帧"计数。

> 说明：`Monitor.exe` 是 GUI 程序，qDebug 在 Windows 上默认走调试输出，不一定出现在控制台。
> 命令行里要看输出可加环境变量 `QT_ASSUME_STDERR_HAS_CONSOLE=1`；窗口内日志区始终可见。

## 协议

见 `docs/protocol.md`。要点：一行一个 JSON，`\n` 分帧，`type` + `device_id` 必填，
`telemetry` 带 `payload`，`cmd`/`ack` 用 `cmd_id` 配对。
