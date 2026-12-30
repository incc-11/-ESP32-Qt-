"""步骤8 验证用：可复现的告警设备 hys-01（Python 假设备，不依赖模拟器 GUI）。

连接监控端后按固定温度序列上报（监控端默认阈值 35.0 ℃、回差 0.5 ℃、严重余量 3.0 ℃）：
    34.6 → 34.8        低于上限：不应触发
    35.2 → 36.3        超过上限：触发“温度超限”（当前 35.2 / 峰值 36.3；36.3 未到 38.0 仍为警告）
    34.8 → 34.6        回差带内（> 34.5）：保持活动，不应恢复
    34.5 → 34.2        ≤ 上限−回差：在 34.5 这一帧恢复；34.2 不重复触发
随后上报 event：
    sensor_fault active(critical) → 1.2 s 后 cleared     设备事件通道：严重告警 → 恢复
    threshold humi=81.5 active    → 1.2 s 后 cleared     设备阈值通道：本地规则无湿度告警，独立建单 → 恢复

预期（在 Monitor 日志与 SQLite alarms 表中核对）：
    · 仅 3 条告警：温度超限(规则，峰值 36.3，samples=5)、传感器故障(设备)、湿度超限(设备)
    · 温度超限的峰值=36.3、在 34.5 处恢复，34.8/34.6 两帧不恢复
用法：python fake_alarm_device.py [端口] [每步秒数] [结束后保持秒数]
"""
import json
import socket
import sys
import time

HOST = "127.0.0.1"
PORT = int(sys.argv[1]) if len(sys.argv) > 1 else 9000
STEP = float(sys.argv[2]) if len(sys.argv) > 2 else 0.8
HOLD = float(sys.argv[3]) if len(sys.argv) > 3 else 2.0

DEVICE_ID = "hys-01"
TEMP_SEQ = [34.6, 34.8, 35.2, 36.3, 34.8, 34.6, 34.5, 34.2]


def log(text):
    now = time.time()
    ts = time.strftime("%H:%M:%S", time.localtime(now)) + ".%03d" % int((now % 1) * 1000)
    print("[%s] %s" % (ts, text), flush=True)


def encode(obj):
    return (json.dumps(obj, ensure_ascii=False, separators=(",", ":")) + "\n").encode("utf-8")


def now_sec():
    return int(time.time())


def main():
    sock = socket.create_connection((HOST, PORT), timeout=5)
    seq = 0
    event_seq = 0
    hb_seq = 0

    def send(obj):
        sock.sendall(encode(obj))

    def hello():
        send({"type": "hello", "device_id": DEVICE_ID, "fw": "1.0",
              "sensors": ["temp", "humi", "light", "co2"], "seq": 1})

    def heartbeat():
        nonlocal hb_seq
        hb_seq += 1
        send({"type": "heartbeat", "device_id": DEVICE_ID, "seq": hb_seq, "ts": now_sec()})

    def telemetry(temp, humi=50.0, light=200, co2=600):
        nonlocal seq
        seq += 1
        send({"type": "telemetry", "device_id": DEVICE_ID, "seq": seq, "ts": now_sec(),
              "payload": {"temp": temp, "humi": humi, "light": light, "co2": co2}})
        log("telemetry seq=%d temp=%.1f humi=%.1f" % (seq, temp, humi))

    def event(name, state, level, metric=None, value=None, threshold=None, msg=None):
        nonlocal event_seq
        event_seq += 1
        obj = {"type": "event", "device_id": DEVICE_ID, "seq": event_seq, "ts": now_sec(),
               "event": name, "state": state, "level": level}
        if metric is not None:
            obj["metric"] = metric
        if value is not None:
            obj["value"] = value
        if threshold is not None:
            obj["threshold"] = threshold
        if msg:
            obj["msg"] = msg
        send(obj)
        log("event seq=%d %s %s %s" % (event_seq, name, state, level))

    log("连接 %s:%d，设备 %s" % (HOST, PORT, DEVICE_ID))
    hello()
    time.sleep(0.3)
    heartbeat()

    # ① 迟滞序列：34.6/34.8 不触发；35.2 触发；34.8/34.6 保持；34.5 恢复；34.2 不重复触发
    for temp in TEMP_SEQ:
        telemetry(temp)
        time.sleep(STEP)

    # ② 设备事件通道：传感器故障（critical）→ 恢复
    event("sensor_fault", "active", "critical", msg="温度传感器读数异常（脚本注入）")
    time.sleep(1.2)
    telemetry(34.2)
    event("sensor_fault", "cleared", "warning", msg="传感器读数恢复正常（脚本解除）")
    time.sleep(0.3)
    heartbeat()

    # ③ 设备阈值通道：湿度越限（本地规则未触发：遥测湿度一直 50.0）→ 恢复
    event("threshold", "active", "warning", metric="humi", value=81.5, threshold=80.0,
          msg="湿度 81.5 % 超过上限 80.0 %（设备上报）")
    time.sleep(1.2)
    event("threshold", "cleared", "warning", metric="humi", value=50.0, threshold=80.0,
          msg="湿度 50.0 % 回落至恢复阈值 78.0 % 以下（设备上报）")

    log("序列发送完成，保持连接 %.1f s 供截图/核对" % HOLD)
    end = time.time() + HOLD
    while time.time() < end:
        time.sleep(1.0)
        if time.time() < end:
            heartbeat()
    sock.close()
    log("已断开")


if __name__ == "__main__":
    main()
