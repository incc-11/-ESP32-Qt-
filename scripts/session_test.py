"""步骤2 验证脚本：hello 注册 -> 遥测/心跳 -> 序号异常 -> 断线 / 心跳超时。

用法：
    python scripts/session_test.py                 # 默认 127.0.0.1:9000，normal 模式
    python scripts/session_test.py 9000 normal     # 注册 + 遥测 + 序号跳变/重复 + 断开
    python scripts/session_test.py 9000 noreg      # 未 hello 直接发遥测，应被判非法
    python scripts/session_test.py 9000 silent     # hello 后静默 15 s 触发心跳超时，再发心跳恢复
"""
import json
import socket
import sys
import time

HOST = "127.0.0.1"
PORT = int(sys.argv[1]) if len(sys.argv) > 1 else 9000
MODE = sys.argv[2] if len(sys.argv) > 2 else "normal"


def connect():
    deadline = time.time() + 5
    while True:
        try:
            return socket.create_connection((HOST, PORT), timeout=1)
        except OSError:
            if time.time() > deadline:
                raise SystemExit("连接失败：Monitor 未在 %s:%d 监听" % (HOST, PORT))
            time.sleep(0.25)


def send(sock, obj):
    sock.sendall((json.dumps(obj, ensure_ascii=False) + "\n").encode("utf-8"))


def hello(sock, device_id):
    send(sock, {"type": "hello", "device_id": device_id, "fw": "1.0",
                "sensors": ["temp", "humi", "light"], "seq": 1})


def telemetry(sock, device_id, seq, temp):
    send(sock, {"type": "telemetry", "device_id": device_id, "seq": seq, "ts": int(time.time()),
                "payload": {"temp": temp, "humi": 48.2, "light": 320}})


def heartbeat(sock, device_id, seq=0):
    send(sock, {"type": "heartbeat", "device_id": device_id, "seq": seq, "ts": int(time.time())})


def run_normal():
    s = connect()
    hello(s, "py-test-01")
    for i in range(1, 4):
        time.sleep(0.25)
        telemetry(s, "py-test-01", i, 25.0 + i * 0.1)
    time.sleep(0.25)
    heartbeat(s, "py-test-01")
    time.sleep(0.25)
    telemetry(s, "py-test-01", 7, 26.0)   # 序号跳变：期望 4，实际 7
    telemetry(s, "py-test-01", 7, 26.1)   # 序号重复
    time.sleep(0.25)
    s.close()
    print("normal: 已发送 hello + 3 条遥测 + 心跳 + 跳变/重复，并断开连接")


def run_noreg():
    s = connect()
    time.sleep(0.2)
    telemetry(s, "py-test-01", 1, 25.0)   # 没有 hello
    time.sleep(0.3)
    s.close()
    print("noreg: 已在未 hello 的情况下发送遥测")


def run_silent():
    s = connect()
    hello(s, "py-silent-01")
    print("silent: 已 hello，静默 15 s 等待心跳超时（离线阈值 12 s）…")
    time.sleep(15)
    heartbeat(s, "py-silent-01")
    print("silent: 已发送心跳，应重新上线；2 s 后断开")
    time.sleep(2)
    s.close()


def main():
    {"normal": run_normal, "noreg": run_noreg, "silent": run_silent}[MODE]()


if __name__ == "__main__":
    main()
