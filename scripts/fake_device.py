"""步骤7 验证用：假设备群（Python），从监控端视角验证命令下发 / ack 配对 / 超时 / 过期 ack。

连接 127.0.0.1:<port>，默认建 4 台设备，各自扮演一种应答行为：
  t-ok     正常设备：合法命令立即回 ack ok；未知命令 code=1；参数越界 code=2
  t-silent 沉默设备：收到 cmd 只记录，永不回 ack（验证 3 s 超时）
  t-range  拒绝设备：无论什么命令都回 ack error code=2（验证失败 code 展示与红色状态）
  t-late   迟到设备：收到 cmd 后 4.2 s 才回 ack（晚于 3 s 超时，验证过期 ack 被忽略）

用法：python fake_device.py [端口] [持续秒数]   （默认 9000 / 120）
在 Monitor 的“设备控制”页对四台设备依次下发命令即可看到四种结果。
Ctrl+C 可提前结束。
"""
import json
import socket
import sys
import threading
import time

HOST = "127.0.0.1"
PORT = int(sys.argv[1]) if len(sys.argv) > 1 else 9000
DURATION = float(sys.argv[2]) if len(sys.argv) > 2 else 120.0

ROLES = [
    ("t-ok", "ok"),
    ("t-silent", "silent"),
    ("t-range", "range"),
    ("t-late", "late"),
]

LATE_DELAY = 4.2  # > 监控端 3 s 超时
HEARTBEAT_SEC = 5.0
START = time.time()
PRINT_LOCK = threading.Lock()


def log(text):
    with PRINT_LOCK:
        now = time.time()
        ts = time.strftime("%H:%M:%S", time.localtime(now)) + ".%03d" % int((now % 1) * 1000)
        print("[%s] %s" % (ts, text), flush=True)


def now_sec():
    return int(time.time())


def ok_ack(cmd_id, device_id, msg):
    return {
        "type": "ack",
        "cmd_id": cmd_id,
        "device_id": device_id,
        "status": "ok",
        "code": 0,
        "msg": msg,
        "ts": now_sec(),
    }


def err_ack(cmd_id, device_id, code, msg):
    return {
        "type": "ack",
        "cmd_id": cmd_id,
        "device_id": device_id,
        "status": "error",
        "code": code,
        "msg": msg,
        "ts": now_sec(),
    }


class FakeDevice(threading.Thread):
    def __init__(self, device_id, role):
        super().__init__(daemon=True)
        self.device_id = device_id
        self.role = role
        self.sock = None
        self.lock = threading.Lock()
        self.stop_evt = threading.Event()
        self.hb_seq = 0
        self.rx_count = 0

    def send_obj(self, obj):
        line = (json.dumps(obj, ensure_ascii=False) + "\n").encode("utf-8")
        self.send_raw(line)

    def send_raw(self, data):
        with self.lock:
            if not self.sock:
                return False
            try:
                self.sock.sendall(data)
                return True
            except OSError as e:
                log("%s 发送失败：%s" % (self.device_id, e))
                return False

    def run(self):
        deadline = START + DURATION
        while time.time() < deadline and not self.stop_evt.is_set():
            try:
                self.sock = socket.create_connection((HOST, PORT), timeout=2.0)
            except OSError as e:
                log("%s 连接 %s:%d 失败：%s，1 s 后重试" % (self.device_id, HOST, PORT, e))
                time.sleep(1.0)
                continue

            self.sock.settimeout(0.4)
            log("%s 已连接 %s:%d（角色=%s）" % (self.device_id, HOST, PORT, self.role))
            self.send_obj({
                "type": "hello",
                "device_id": self.device_id,
                "fw": "test-1.0",
                "sensors": ["temp", "humi", "light", "co2"],
                "seq": 1,
            })
            self.hb_seq = 0
            last_hb = time.time()
            buf = b""
            try:
                while time.time() < deadline and not self.stop_evt.is_set():
                    if time.time() - last_hb >= HEARTBEAT_SEC:
                        self.hb_seq += 1
                        self.send_obj({
                            "type": "heartbeat",
                            "device_id": self.device_id,
                            "seq": self.hb_seq,
                            "ts": now_sec(),
                        })
                        last_hb = time.time()
                    try:
                        data = self.sock.recv(65536)
                    except socket.timeout:
                        continue
                    except OSError:
                        break
                    if data == b"":
                        break
                    buf += data
                    while b"\n" in buf:
                        line, buf = buf.split(b"\n", 1)
                        if line.strip():
                            self.handle_line(line)
            finally:
                with self.lock:
                    try:
                        self.sock.close()
                    except OSError:
                        pass
                    self.sock = None
                log("%s 连接断开" % self.device_id)
                if time.time() < deadline and not self.stop_evt.is_set():
                    time.sleep(0.8)

    def handle_line(self, line):
        try:
            o = json.loads(line.decode("utf-8"))
        except Exception as e:
            log("%s 收到无法解析的帧：%s | %s" % (self.device_id, e, line[:80]))
            return
        if o.get("type") != "cmd":
            return
        self.rx_count += 1
        cmd_id = o.get("cmd_id")
        name = o.get("name")
        params = o.get("params") or {}
        log("%s ← cmd cmd_id=%s %s %s" % (self.device_id, cmd_id, name,
                                          json.dumps(params, ensure_ascii=False)))

        if self.role == "silent":
            log("%s   （silent）不回应，用于验证监控端 3 s 超时" % self.device_id)
            return

        if self.role == "range":
            if name == "set_sample_period":
                msg = "ms 超出范围 100~10000（模拟设备拒绝）"
            else:
                msg = "temp_high 超出范围 0~80（模拟设备拒绝）"
            self.send_obj(err_ack(cmd_id, self.device_id, 2, msg))
            log("%s   → ack error code=2 %s" % (self.device_id, msg))
            return

        if self.role == "late":
            log("%s   （late）将在 %.1f s 后回 ack，晚于监控端 3 s 超时" %
                (self.device_id, LATE_DELAY))
            t = threading.Timer(LATE_DELAY, lambda cid=cmd_id, n=name: (
                self.send_obj(ok_ack(cid, self.device_id, "late ack for %s" % n)),
                log("%s   → 迟到 ack 已发出 cmd_id=%s（应被监控端忽略）" % (self.device_id, cid)),
            ))
            t.daemon = True
            t.start()
            return

        # role == "ok"：按协议语义应答
        if name == "set_sample_period":
            ms = params.get("ms")
            if isinstance(ms, (int, float)) and not isinstance(ms, bool) and 100 <= ms <= 10000:
                msg = "sample_period_ms=%d" % int(ms)
                self.send_obj(ok_ack(cmd_id, self.device_id, msg))
                log("%s   → ack ok %s" % (self.device_id, msg))
            else:
                msg = "ms 超出范围 100~10000"
                self.send_obj(err_ack(cmd_id, self.device_id, 2, msg))
                log("%s   → ack error code=2 %s" % (self.device_id, msg))
        elif name == "set_threshold":
            msg = "temp_high=%s humi_high=%s co2_high=%s" % (
                params.get("temp_high"), params.get("humi_high"), params.get("co2_high"))
            self.send_obj(ok_ack(cmd_id, self.device_id, msg))
            log("%s   → ack ok %s" % (self.device_id, msg))
        else:
            msg = "未知命令：%s" % name
            self.send_obj(err_ack(cmd_id, self.device_id, 1, msg))
            log("%s   → ack error code=1 %s" % (self.device_id, msg))


def main():
    log("假设备群启动：%d 台 → %s:%d，持续 %.0f s" % (len(ROLES), HOST, PORT, DURATION))
    for dev, role in ROLES:
        log("  %-9s 角色=%s" % (dev, role))
    log("请在 Monitor 的“设备控制”页依次对 t-ok / t-silent / t-range / t-late 下发命令")
    threads = [FakeDevice(dev, role) for dev, role in ROLES]
    for t in threads:
        t.start()
    try:
        while time.time() < START + DURATION and any(t.is_alive() for t in threads):
            time.sleep(0.5)
    except KeyboardInterrupt:
        log("收到 Ctrl+C，正在停止…")
    for t in threads:
        t.stop_evt.set()
        with t.lock:
            if t.sock:
                try:
                    t.sock.shutdown(socket.SHUT_RDWR)
                except OSError:
                    pass
                try:
                    t.sock.close()
                except OSError:
                    pass
    for t in threads:
        t.join(timeout=2.0)
    log("结束。")


if __name__ == "__main__":
    main()
