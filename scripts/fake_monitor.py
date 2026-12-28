"""步骤4 补充验证：用假监控端（Python）验证模拟器对 cmd 的应答与周期生效。

做法：在 9000 端口临时扮演监控端，接收模拟器节点上报；给 sim-01 下发
set_sample_period(500) 与一条未知命令，统计 ack 与下发前后的遥测间隔。

用法：python fake_monitor.py [秒数]   默认 14
"""
import json
import socket
import sys
import threading
import time

HOST = "127.0.0.1"
PORT = 9000
DURATION = float(sys.argv[1]) if len(sys.argv) > 1 else 14.0

lock = threading.Lock()
# 每设备的遥测时间戳、最近 seq、收到的 ack
tel_times = {}
last_seq = {}
acks = {}
hello_seen = set()
cmd_sent = False
start_time = time.time()


def handle(conn, addr):
    global cmd_sent
    buf = b""
    conn.settimeout(0.5)
    while time.time() - start_time < DURATION:
        try:
            data = conn.recv(65536)
        except socket.timeout:
            data = None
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
                    print("  [bad frame from sim?]", e, line[:80])
                    continue
                t = o.get("type")
                dev = o.get("device_id")
                if t == "hello":
                    with lock:
                        hello_seen.add(dev)
                    print("  hello from", dev, "fw", o.get("fw"))
                elif t == "telemetry":
                    with lock:
                        tel_times.setdefault(dev, []).append((time.time(), o.get("seq")))
                        last_seq[dev] = o.get("seq")
                elif t == "ack":
                    with lock:
                        acks[o.get("cmd_id")] = o
                    print("  ack", o.get("cmd_id"), o.get("status"), "code", o.get("code"),
                          "msg", o.get("msg"))

        # 等 sim-01 连续上报几条后下发命令
        with lock:
            ready = len(tel_times.get("sim-01", [])) >= 3
        if ready and not cmd_sent:
            cmd_sent = True
            send(conn, {"type": "cmd", "cmd_id": "c-test-1", "device_id": "sim-01",
                        "name": "set_sample_period", "params": {"ms": 500}, "seq": 1})
            send(conn, {"type": "cmd", "cmd_id": "c-test-2", "device_id": "sim-01",
                        "name": "no_such_cmd", "params": {}, "seq": 2})
            print("  -> 已向 sim-01 下发 set_sample_period(500) 与 no_such_cmd")
    conn.close()


def send(conn, obj):
    conn.sendall((json.dumps(obj, ensure_ascii=False) + "\n").encode("utf-8"))


def main():
    srv = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    srv.bind((HOST, PORT))
    srv.listen(8)
    srv.settimeout(1.0)
    print("假监控端监听 %s:%d，等待模拟器节点重连（每 3 s 重试）…" % (HOST, PORT))
    threads = []
    while time.time() - start_time < DURATION:
        try:
            conn, addr = srv.accept()
        except socket.timeout:
            continue
        t = threading.Thread(target=handle, args=(conn, addr), daemon=True)
        t.start()
        threads.append(t)
    srv.close()
    for t in threads:
        t.join(timeout=1.0)

    print("\n=== 结果汇总 ===")
    print("hello 设备:", sorted(hello_seen))
    for dev in ("sim-01",):
        ts = [t for t, _ in tel_times.get(dev, [])]
        if len(ts) >= 2:
            gaps = [round(ts[i + 1] - ts[i], 2) for i in range(len(ts) - 1)]
            print(dev, "遥测条数", len(ts), "间隔(s):", gaps)
    for cid, o in sorted(acks.items()):
        print("ack", cid, o.get("status"), o.get("code"), o.get("msg"))
    print("ack 数量:", len(acks), "| 期望 2 条（c-test-1 ok, c-test-2 error）")


if __name__ == "__main__":
    main()
