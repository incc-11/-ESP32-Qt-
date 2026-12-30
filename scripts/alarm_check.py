"""步骤8 验证用：读取 SQLite alarms 表，汇总告警历史与当前状态。

用法：python alarm_check.py [数据库路径] [--json]
    数据库默认 <工程根>/bin/data/monitor.db
    Monitor 运行中也可读取（WAL 模式）；退出码 2 表示库文件不存在或读取失败
"""
import glob
import json
import os
import sqlite3
import sys
import time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DEFAULT_DB = os.path.join(ROOT, "bin", "data", "monitor.db")

STATE_TEXT = {0: "活动", 1: "已确认", 2: "已恢复"}
SEVERITY_TEXT = {0: "警告", 1: "严重"}
SOURCE_TEXT = {"rule": "规则判定", "device": "设备上报"}


def clock(ms):
    if not ms:
        return "—"
    return time.strftime("%H:%M:%S", time.localtime(ms / 1000.0))


def fmt(metric, value):
    if value is None:
        return "—"
    unit = {"temp": "℃", "humi": "%", "co2": "ppm"}.get(metric, "")
    if metric == "co2":
        return "%d %s" % (round(value), unit)
    return "%.1f %s" % (value, unit)


def main():
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    as_json = "--json" in sys.argv
    db_path = args[0] if args else DEFAULT_DB
    if not os.path.exists(db_path):
        print("数据库不存在：" + db_path)
        sys.exit(2)
    try:
        con = sqlite3.connect(db_path, timeout=3)
        rows = con.execute(
            "SELECT alarm_id, device_id, metric, title, source, severity, state, value, peak, "
            "threshold, has_value, has_threshold, started_ms, updated_ms, acked_ms, ended_ms, "
            "samples, message FROM alarms ORDER BY started_ms DESC, alarm_id DESC").fetchall()
        con.close()
    except sqlite3.Error as exc:
        print("读取 alarms 表失败：%s" % exc)
        sys.exit(2)

    alarms = []
    for r in rows:
        alarms.append({
            "alarm_id": r[0], "device_id": r[1], "metric": r[2], "title": r[3],
            "source": r[4], "severity": r[5], "state": r[6],
            "value": r[7] if r[10] else None,
            "peak": r[8] if r[10] else None,
            "threshold": r[9] if r[11] else None,
            "started_ms": r[12], "updated_ms": r[13], "acked_ms": r[14], "ended_ms": r[15],
            "samples": r[16], "message": r[17],
        })

    active = sum(1 for a in alarms if a["state"] != 2)
    acked = sum(1 for a in alarms if a["state"] == 1)
    cleared = sum(1 for a in alarms if a["state"] == 2)

    if as_json:
        print(json.dumps({"db": db_path, "total": len(alarms), "active": active,
                          "acked": acked, "cleared": cleared, "alarms": alarms},
                         ensure_ascii=False, indent=2))
        return

    print("数据库：%s" % db_path)
    print("告警共 %d 条（活动 %d / 已确认未恢复 %d / 已恢复 %d）" % (len(alarms), active, acked, cleared))
    for a in alarms:
        line = "  %s | %-3s | %-7s | %-8s | %-4s | %-4s | 当前 %s | 峰值 %s | 阈值 %s | 开始 %s | 确认 %s | 恢复 %s | 采样 %d" % (
            a["alarm_id"], STATE_TEXT.get(a["state"], "?"), a["device_id"], a["title"],
            SEVERITY_TEXT.get(a["severity"], "?"), SOURCE_TEXT.get(a["source"], a["source"]),
            fmt(a["metric"], a["value"]), fmt(a["metric"], a["peak"]), fmt(a["metric"], a["threshold"]),
            clock(a["started_ms"]), clock(a["acked_ms"]), clock(a["ended_ms"]), a["samples"])
        print(line)
        if a["message"]:
            print("          说明：%s" % a["message"])


if __name__ == "__main__":
    main()
