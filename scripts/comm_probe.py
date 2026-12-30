"""步骤9 验证用：通信质量探针设备（Python，假设备 probe-01）。

按固定时间线向监控端发送一段“有质量问题的会话”，用来核对「通信日志」页的统计口径：
  会话 1：hello -> telemetry seq=1..4（正常）
          -> telemetry seq=8（跳号：缺 5,6,7，丢失 3）
          -> telemetry seq=8（重复 1）
          -> telemetry seq=7（乱序 1）
          -> telemetry seq=9、10（恢复正常）
          -> 一行非法 JSON（监控端记非法帧 + 归属到 probe-01 的异常帧）
          -> 主动断开（掉线 1：连接断开）
  会话 2：1.6 s 后重连并重新 hello（会话 2 → 重连 1）
          -> telemetry seq=1、2（新会话序号从头开始，不判丢包）
          -> 静默（不再发任何帧），等监控端 12 s 心跳超时判离线（掉线 2，其中超时 1）
若期间监控端下发 cmd（在“设备控制”页对 probe-01 下发），脚本 2 ms 后回 ack ok，用于统计命令时延。

用法：python comm_probe.py [端口] [--device probe-01] [--hold 20]
      --hold 静默等待秒数（需大于 12 s 才能看到心跳超时离线，默认 20）
"""
import argparse
import json
import socket
import threading
import time

PRINT_LOCK = threading.Lock()


def log(text):
    with PRINT_LOCK:
        now = time.time()
        ts = time.strftime("%H:%M:%S", time.localtime(now)) + ".%03d" % int((now % 1) * 1000)
        print("[%s] %s" % (ts, text), flush=True)


class Probe:
    def __init__(self, port, device):
        self.port = port
        self.device = device
        self.sock = None
        self.stop = False
        self.seq = 0
        self.telemetry_sent = 0

    # ---- 发送 ----
    def send_raw(self, data):
        try:
            self.sock.sendall(data)
        except OSError as exc:
            log("发送失败：%s" % exc)

    def send_obj(self, obj):
        self.send_raw(json.dumps(obj, ensure_ascii=False).encode("utf-8") + b"\n")

    def hello(self):
        self.seq = 0
        self.send_obj({
            "type": "hello",
            "device_id": self.device,
            "fw": "0.9-probe",
            "sensors": ["temp", "humi", "co2"],
            "seq": 0,
        })
        log("→ hello %s（新会话，seq 从头开始）" % self.device)

    def telemetry(self, seq, note=""):
        self.seq += 1
        payload = {
            "temp": round(24.0 + seq * 0.3, 1),
            "humi": round(50.0 + seq * 0.5, 1),
            "co2": 600 + seq * 10,
        }
        self.send_obj({
            "type": "telemetry",
            "device_id": self.device,
            "seq": seq,
            "ts": int(time.time()),
            "payload": payload,
        })
        self.telemetry_sent += 1
        log("→ telemetry seq=%d%s" % (seq, ("　# " + note) if note else ""))

    # ---- 连接与接收（应答监控端下发的命令） ----
    def connect(self, label):
        s = socket.create_connection(("127.0.0.1", self.port), timeout=5)
        s.settimeout(0.2)
        self.sock = s
        log("已连接 127.0.0.1:%d（%s）" % (self.port, label))
        threading.Thread(target=self.reader, args=(s,), daemon=True).start()
        self.hello()

    def reader(self, s):
        buf = b""
        while not self.stop:
            try:
                chunk = s.recv(4096)
            except socket.timeout:
                continue
            except OSError:
                break
            if not chunk:
                log("连接已被监控端关闭")
                break
            buf += chunk
            while b"\n" in buf:
                line, buf = buf.split(b"\n", 1)
                self.on_line(s, line)

    def on_line(self, s, line):
        try:
            msg = json.loads(line.decode("utf-8"))
        except Exception:
            return
        if msg.get("type") != "cmd":
            return
        log("← cmd %s %s(%s)" % (msg.get("cmd_id"), msg.get("name"),
                                 json.dumps(msg.get("params", {}), ensure_ascii=False)))
        time.sleep(0.002)  # 2 ms 处理时延
        self.send_obj({
            "type": "ack",
            "cmd_id": msg.get("cmd_id"),
            "device_id": self.device,
            "status": "ok",
            "code": 0,
            "msg": "probe 已执行",
            "ts": int(time.time()),
        })
        log("→ ack ok cmd_id=%s" % msg.get("cmd_id"))

    def close(self):
        if not self.sock:
            return
        try:
            self.sock.shutdown(socket.SHUT_RDWR)
        except OSError:
            pass
        try:
            self.sock.close()
        except OSError:
            pass
        self.sock = None
        log("主动断开连接（监控端应记：掉线 1 · 连接断开）")

    # ---- 时间线 ----
    def run(self, hold):
        self.connect("会话 1")
        time.sleep(0.6)
        for virtual in (1, 2, 3, 4):
            self.telemetry(virtual, "正常")
            time.sleep(0.4)

        time.sleep(0.2)
        self.telemetry(8, "跳号：缺 5,6,7 → 丢失 3")
        time.sleep(0.5)
        self.telemetry(8, "重复 → 重复 1")
        time.sleep(0.5)
        self.telemetry(7, "乱序（< 上一条 8）→ 乱序 1")
        time.sleep(0.5)
        self.telemetry(9, "正常（上一条有效 seq=8）")
        time.sleep(0.5)

        log("→ 非法 JSON 行（缺右括号，监控端应记非法帧 + 异常帧）")
        self.send_raw(('{"type":"telemetry","device_id":"%s","seq":99,' % self.device).encode("utf-8") + b"\n")
        time.sleep(0.5)
        self.telemetry(10, "正常（非法帧之后）")
        time.sleep(0.6)
        self.close()

        time.sleep(1.6)
        self.connect("会话 2 · 重连")
        time.sleep(0.5)
        self.telemetry(1, "新会话正常")
        time.sleep(0.5)
        self.telemetry(2, "新会话正常")
        log("静默：不再发送任何帧，等待监控端 12 s 心跳超时判离线（保持连接 %.0f s）…" % hold)
        time.sleep(hold)
        if self.sock:
            log("探针结束：关闭连接（此时设备已因心跳超时离线）")
        self.stop = True
        self.close()


def main():
    parser = argparse.ArgumentParser(description="步骤9 通信质量探针设备")
    parser.add_argument("port", nargs="?", type=int, default=9000)
    parser.add_argument("--device", default="probe-01")
    parser.add_argument("--hold", type=float, default=20.0)
    args = parser.parse_args()

    probe = Probe(args.port, args.device)
    try:
        probe.run(args.hold)
    except KeyboardInterrupt:
        log("手动中断")
        probe.stop = True
        probe.close()


if __name__ == "__main__":
    main()
