#!/usr/bin/env python
# -*- coding: utf-8 -*-
"""检查 Monitor 的 SQLite 数据库内容（步骤6 验收脚本，不依赖 Qt）。

用法:
    python scripts/db_check.py [数据库路径] [--json]

默认数据库路径为 <工程根>/bin/data/monitor.db。
输出:
    - 文件信息、journal_mode、user_version、quick_check
    - 总行数 / 设备数
    - 每台设备: 条数、seq 范围、接收时间范围、四个指标缺失(NULL)条数、序号异常数
    - 末行样例（含 payload），用于核对入库内容与原始报文一致
退出码:
    0 = 检查通过；2 = 数据库不存在/打不开/完整性检查失败
"""
from __future__ import annotations

import argparse
import datetime
import json
import os
import sqlite3
import sys

METRICS = ("temp", "humi", "light", "co2")


def fmt_ms(ms: int) -> str:
    if not ms:
        return "-"
    return datetime.datetime.fromtimestamp(ms / 1000.0).strftime("%H:%M:%S.%f")[:-3]


def fmt_ts(sec: int) -> str:
    if not sec:
        return "-"
    return datetime.datetime.fromtimestamp(sec).strftime("%Y-%m-%d %H:%M:%S")


def inspect(db_path: str) -> dict:
    if not os.path.exists(db_path):
        raise FileNotFoundError(db_path)
    conn = sqlite3.connect(db_path, timeout=5.0)
    conn.row_factory = sqlite3.Row
    cur = conn.cursor()
    cur.execute("PRAGMA busy_timeout=5000")

    report: dict = {"db": os.path.abspath(db_path), "size": os.path.getsize(db_path)}
    report["journal_mode"] = cur.execute("PRAGMA journal_mode").fetchone()[0]
    report["user_version"] = cur.execute("PRAGMA user_version").fetchone()[0]
    report["quick_check"] = cur.execute("PRAGMA quick_check").fetchone()[0]
    report["columns"] = [r[1] for r in cur.execute("PRAGMA table_info(telemetry)").fetchall()]
    report["indexes"] = [r[1] for r in cur.execute("PRAGMA index_list(telemetry)").fetchall()]

    total = cur.execute("SELECT COUNT(*) FROM telemetry").fetchone()[0]
    report["total"] = total
    report["devices_total"] = cur.execute(
        "SELECT COUNT(DISTINCT device_id) FROM telemetry").fetchone()[0]

    devices = []
    for dev in cur.execute(
            "SELECT device_id, COUNT(*) AS n, MIN(seq) AS min_seq, MAX(seq) AS max_seq,"
            " MIN(recv_ms) AS first_ms, MAX(recv_ms) AS last_ms"
            " FROM telemetry GROUP BY device_id ORDER BY device_id").fetchall():
        d = {
            "device_id": dev["device_id"],
            "rows": dev["n"],
            "min_seq": dev["min_seq"],
            "max_seq": dev["max_seq"],
            "first_ms": dev["first_ms"],
            "last_ms": dev["last_ms"],
            "first_local": fmt_ms(dev["first_ms"]),
            "last_local": fmt_ms(dev["last_ms"]),
            "missing": {},
            "seq_anomalies": [],
            "restarts": 0,
        }
        for m in METRICS:
            d["missing"][m] = cur.execute(
                f"SELECT COUNT(*) FROM telemetry WHERE device_id=? AND {m} IS NULL",
                (dev["device_id"],)).fetchone()[0]

        # 按接收顺序核对 seq 连续性：正常应逐条 +1；seq 回到 1 视为设备重连重启
        prev = None
        rows = cur.execute(
            "SELECT id, seq FROM telemetry WHERE device_id=? ORDER BY recv_ms ASC, id ASC",
            (dev["device_id"],)).fetchall()
        for r in rows:
            seq = int(r["seq"])
            if prev is not None:
                if seq == 1 and prev != 1:
                    d["restarts"] += 1
                elif seq != prev + 1:
                    kind = "重复" if seq == prev else ("跳变" if seq > prev + 1 else "回退")
                    d["seq_anomalies"].append(
                        {"id": int(r["id"]), "prev": prev, "seq": seq, "kind": kind})
            prev = seq
        devices.append(d)

    report["devices"] = devices
    last = cur.execute(
        "SELECT id, device_id, seq, dev_ts, recv_ms, temp, humi, light, co2, payload"
        " FROM telemetry ORDER BY id DESC LIMIT 1").fetchone()
    report["last_row"] = dict(last) if last else None
    conn.close()
    return report


def print_report(r: dict) -> None:
    print(f"数据库: {r['db']}  ({r['size']} 字节)")
    print(f"journal_mode={r['journal_mode']}  user_version={r['user_version']}  "
          f"quick_check={r['quick_check']}  sqlite={sqlite3.sqlite_version}")
    print(f"列: {', '.join(r['columns'])}")
    print(f"索引: {', '.join(r['indexes'])}")
    print(f"总行数: {r['total']}  设备数: {r['devices_total']}")
    if not r["devices"]:
        return

    print()
    header = f"{'设备':<10}{'条数':>6}{'seq范围':>14}{'首次接收':>14}{'末次接收':>14}" \
             f"{'NULL(temp/humi/light/co2)':>26}{'重启':>6}{'序号异常':>8}"
    print(header)
    for d in r["devices"]:
        nulls = "/".join(str(d["missing"][m]) for m in METRICS)
        print(f"{d['device_id']:<10}{d['rows']:>6}{str(d['min_seq']) + '..' + str(d['max_seq']):>14}"
              f"{d['first_local']:>14}{d['last_local']:>14}{nulls:>26}{d['restarts']:>6}"
              f"{len(d['seq_anomalies']):>8}")
        for a in d["seq_anomalies"][:5]:
            print(f"    ! id={a['id']} {a['kind']}: {a['prev']} -> {a['seq']}")

    last = r["last_row"]
    if last:
        print()
        print("末行样例:")
        print(f"  id={last['id']} device={last['device_id']} seq={last['seq']} "
              f"dev_ts={fmt_ts(last['dev_ts'])} recv={fmt_ms(last['recv_ms'])}")
        print(f"  temp={last['temp']} humi={last['humi']} light={last['light']} co2={last['co2']}")
        print(f"  payload={last['payload']}")


def main() -> int:
    here = os.path.dirname(os.path.abspath(__file__))
    default_db = os.path.join(os.path.dirname(here), "bin", "data", "monitor.db")
    ap = argparse.ArgumentParser(description="检查 Monitor SQLite 入库结果")
    ap.add_argument("db", nargs="?", default=default_db, help="数据库文件路径")
    ap.add_argument("--json", action="store_true", help="输出 JSON 便于脚本断言")
    args = ap.parse_args()

    try:
        report = inspect(args.db)
    except (FileNotFoundError, sqlite3.Error) as exc:
        print(f"无法读取数据库: {exc}", file=sys.stderr)
        return 2

    if args.json:
        print(json.dumps(report, ensure_ascii=False, indent=2))
    else:
        print_report(report)
    return 0 if report["quick_check"] == "ok" else 2


if __name__ == "__main__":
    sys.exit(main())
