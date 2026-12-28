"""步骤1 验证脚本：向 Monitor 发送若干行 NDJSON，用来确认监听、分帧、解析是否正常。

用法：
    python scripts/send_test.py            # 默认发到 127.0.0.1:9000
    python scripts/send_test.py 9001       # 指定端口
"""
import json
import socket
import sys
import time

HOST = "127.0.0.1"
PORT = int(sys.argv[1]) if len(sys.argv) > 1 else 9000


def connect_with_retry(timeout=5.0):
    deadline = time.time() + timeout
    while True:
        try:
            return socket.create_connection((HOST, PORT), timeout=1)
        except OSError:
            if time.time() > deadline:
                raise SystemExit("连接失败：Monitor 未在 %s:%d 监听" % (HOST, PORT))
            time.sleep(0.25)


def main():
    sock = connect_with_retry()
    now = int(time.time())

    # 1) 3 条合法报文
    sock.sendall((json.dumps({"type": "hello", "device_id": "py-test-01", "fw": "1.0",
                              "sensors": ["temp", "humi", "light"], "seq": 1}) + "\n").encode())
    sock.sendall((json.dumps({"type": "telemetry", "device_id": "py-test-01", "seq": 2, "ts": now,
                              "payload": {"temp": 25.3, "humi": 48.2, "light": 320}}) + "\n").encode())
    sock.sendall((json.dumps({"type": "heartbeat", "device_id": "py-test-01", "seq": 3,
                              "ts": now}) + "\n").encode())

    # 2) 2 条故意构造的非法帧：缺 payload、非 JSON
    sock.sendall(b'{"type":"telemetry","device_id":"py-test-01"}\n')
    sock.sendall(b"not-a-json\n")

    time.sleep(0.3)
    sock.close()
    print("已发送 5 行（3 条合法 + 2 条非法），请查看 Monitor 的 qDebug 输出")


if __name__ == "__main__":
    main()
