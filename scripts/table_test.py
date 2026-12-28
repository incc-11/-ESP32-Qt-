"""步骤3 验证脚本：3 台设备同时在线，验证设备表的状态灯、排序与离线原因。

场景：
  sim-01  正常设备：hello + 1Hz 遥测 + 心跳，全程在线
  sim-02  运行约 4 s 后主动断开        -> 应为"离线 / 连接断开"
  sim-03  hello 后静默 15 s 不再上报   -> 应为"离线 / 心跳超时（12000 ms 内无任何有效报文）"

用法：python scripts/table_test.py [端口]        默认 9000
"""
import json
import socket
import sys
import time

HOST = "127.0.0.1"
PORT = int(sys.argv[1]) if len(sys.argv) > 1 else 9000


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


def hello(sock, device_id, fw="1.0"):
    send(sock, {"type": "hello", "device_id": device_id, "fw": fw,
                "sensors": ["temp", "humi", "light", "co2"], "seq": 1})


def telemetry(sock, device_id, seq, temp):
    send(sock, {"type": "telemetry", "device_id": device_id, "seq": seq, "ts": int(time.time()),
                "payload": {"temp": temp, "humi": 48.2, "light": 320, "co2": 612}})


def heartbeat(sock, device_id):
    send(sock, {"type": "heartbeat", "device_id": device_id, "seq": 0, "ts": int(time.time())})


def main():
    s1 = connect()
    hello(s1, "sim-01")
    s2 = connect()
    hello(s2, "sim-02", fw="1.1")
    s3 = connect()
    hello(s3, "sim-03", fw="0.9")

    seq = 0
    t0 = time.time()
    closed2 = False
    print("三台设备已 hello，开始 1 Hz 上报，总时长约 16 s …")
    while time.time() - t0 < 16:
        seq += 1
        telemetry(s1, "sim-01", seq, 24.0 + seq * 0.1)
        if not closed2:
            telemetry(s2, "sim-02", seq, 36.0 + seq * 0.1)  # 温度偏高，后续步骤用于告警演示
        if seq % 3 == 0:
            heartbeat(s1, "sim-01")
        if not closed2 and time.time() - t0 > 4:
            s2.close()          # sim-02：连接断开
            closed2 = True
            print("sim-02 已在 %.1f s 断开连接" % (time.time() - t0))
        time.sleep(1)

    print("sim-03 已静默超过 12 s，应已被判心跳超时离线；结束脚本")
    s1.close()
    s3.close()


if __name__ == "__main__":
    main()
