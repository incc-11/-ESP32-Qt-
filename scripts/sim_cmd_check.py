"""步骤7 验证用：假监控端（Python）直接给真实 Simulator 下发命令，验证设备侧命令处理。

覆盖：
  set_sample_period(500)                          -> ok code=0，且遥测间隔变为约 0.5 s
  set_sample_period(50)                           -> error code=2（参数越界）
  set_threshold(36.5, 85, 1200)                   -> ok code=0（阈值被接受）
  set_threshold(temp_high=99, ...)                -> error code=2（参数越界）
  no_such_cmd                                     -> error code=1（未知命令）

用法：先不要启动 Monitor；启动 Simulator（默认 127.0.0.1:9000，1 个节点即可），
      再运行：python sim_cmd_check.py [端口] [秒数]   （默认 9000 / 12）
脚本在 9000 端口临时扮演监控端，等待模拟器节点连入后依次下发命令并统计 ack 与遥测间隔。
"""
import json
import socket
import sys
import threading
import time

HOST = "127.0.0.1"
PORT = int(sys.argv[1]) if len(sys.argv) > 1 else 9000
DURATION = float(sys.argv[2]) if len(sys.argv) > 2 else 12.0

START = time.time()
LOCK = threading.Lock()
STATE = {
    "hello": False,
    "tel_times": [],
    "acks": {},
}


def send(conn, obj):
    conn.sendall((json.dumps(obj, ensure_ascii=False) + "\n").encode("utf-8"))


def handle(conn, addr):
    conn.settimeout(0.4)
    buf = b""
    sent_phase = 0
    while time.time() - START < DURATION:
        try:
            data = conn.recv(65536)
        except socket.timeout:
            data = None
        except OSError:
            break
        if data == b"":
            break
        if data:
            buf += data
            while b"\n" in buf:
                line, buf = buf.split(b"\n", 1)
                if not line.strip():
                    continue
                try:
                    o = json.loads(line.decode("utf-8"))
                except Exception as e:
                    print("  [bad frame]", e, line[:80])
                    continue
                t = o.get("type")
                if t == "hello":
                    with LOCK:
                        STATE["hello"] = True
                    print("  hello from", o.get("device_id"), "fw", o.get("fw"))
                elif t == "telemetry":
                    with LOCK:
                        STATE["tel_times"].append(time.time())
                elif t == "ack":
                    with LOCK:
                        STATE["acks"][o.get("cmd_id")] = o
                    print("  ack %-10s status=%-5s code=%-2s msg=%s" %
                          (o.get("cmd_id"), o.get("status"), o.get("code"), o.get("msg")))

        with LOCK:
            n_tel = len(STATE["tel_times"])
            hello = STATE["hello"]
        dev = "sim-01"
        if hello and sent_phase == 0 and n_tel >= 2:
            send(conn, {"type": "cmd", "cmd_id": "c-1", "device_id": dev,
                        "name": "set_sample_period", "params": {"ms": 500}, "seq": 1})
            print("  -> c-1 set_sample_period(500)")
            sent_phase = 1
        elif sent_phase == 1 and n_tel >= 6:
            send(conn, {"type": "cmd", "cmd_id": "c-2", "device_id": dev,
                        "name": "set_sample_period", "params": {"ms": 50}, "seq": 2})
            send(conn, {"type": "cmd", "cmd_id": "c-3", "device_id": dev,
                        "name": "set_threshold",
                        "params": {"temp_high": 36.5, "humi_high": 85, "co2_high": 1200}, "seq": 3})
            send(conn, {"type": "cmd", "cmd_id": "c-4", "device_id": dev,
                        "name": "set_threshold",
                        "params": {"temp_high": 99, "humi_high": 85, "co2_high": 1200}, "seq": 4})
            send(conn, {"type": "cmd", "cmd_id": "c-5", "device_id": dev,
                        "name": "no_such_cmd", "params": {}, "seq": 5})
            print("  -> c-2 周期越界 / c-3 阈值合法 / c-4 阈值越界 / c-5 未知命令")
            sent_phase = 2
    conn.close()


def check_acks():
    expected = {
        "c-1": ("ok", 0),
        "c-2": ("error", 2),
        "c-3": ("ok", 0),
        "c-4": ("error", 2),
        "c-5": ("error", 1),
    }
    ok = True
    print("\n=== 结果汇总 ===")
    for cid, (st, code) in expected.items():
        got = STATE["acks"].get(cid)
        if not got:
            print("  %-4s 缺失" % cid)
            ok = False
            continue
        good = got.get("status") == st and got.get("code") == code
        ok = ok and good
        print("  %-4s 期望 %-5s code=%d -> 实际 %-5s code=%s %s" %
              (cid, st, code, got.get("status"), got.get("code"), "✓" if good else "✗"))
    times = STATE["tel_times"]
    if len(times) >= 3:
        gaps = [round(times[i + 1] - times[i], 3) for i in range(len(times) - 1)]
        tail = [g for g in gaps[-4:]]
        print("  遥测间隔（末 4 个，期望约 0.5 s）：", tail)
        if tail and not all(0.35 <= g <= 0.75 for g in tail):
            ok = False
    else:
        print("  遥测条数不足：", len(times))
        ok = False
    print("结论：", "全部通过" if ok else "存在不符合预期的项")
    return ok


def main():
    srv = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    srv.bind((HOST, PORT))
    srv.listen(4)
    srv.settimeout(0.5)
    print("假监控端监听 %s:%d，等待模拟器连入…" % (HOST, PORT))
    threads = []
    while time.time() - START < DURATION:
        try:
            conn, addr = srv.accept()
        except socket.timeout:
            continue
        print("  连入：", addr)
        t = threading.Thread(target=handle, args=(conn, addr), daemon=True)
        t.start()
        threads.append(t)
    srv.close()
    for t in threads:
        t.join(timeout=1.0)
    sys.exit(0 if check_acks() else 1)


if __name__ == "__main__":
    main()
