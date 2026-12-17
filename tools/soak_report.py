#!/usr/bin/env python3
"""Summarise a tools/soak_log.sh log: restarts, heap trend, supply, Wi-Fi, poll freshness."""
import re, sys
rows, missing = [], 0
for line in open(sys.argv[1]):
    if line.startswith("#"): continue
    if "NO_RESPONSE" in line: missing += 1; continue
    kv = dict(re.findall(r"(\w+)=(-?[\w.]+)", line))
    if "up" in kv: rows.append((line[:19], kv))
if not rows: sys.exit("no samples")
num = lambda k: [int(r[1][k]) for r in rows]
up, heap, blk, vcc, rssi, age = num("up"), num("heap"), num("maxblk"), num("vcc"), num("rssi"), num("last_ok_age")
restarts = sum(1 for a, b in zip(up, up[1:]) if b < a)
n = len(heap); q = max(1, n // 4)
first, last = sum(heap[:q]) / q, sum(heap[-q:]) / q
errs = sorted({(r[1]["err"], r[1]["http"]) for r in rows if r[1]["err"] != "0"})
print(f"samples {n} ok, {missing} no response   ({rows[0][0]} .. {rows[-1][0]})")
print(f"firmware {sorted({r[1]['fw'] for r in rows})}, uptime {up[0]} -> {up[-1]} s, restarts seen: {restarts}")
print(f"heap     min {min(heap)}  max {max(heap)}  first-quarter avg {first:.0f} -> last-quarter avg {last:.0f} ({last-first:+.0f})")
print(f"maxblk   min {min(blk)}  (TLS needs ~17000 contiguous)")
print(f"vcc      min {min(vcc)} mV  max {max(vcc)} mV")
print(f"rssi     {min(rssi)} .. {max(rssi)} dBm")
print(f"last_ok_age max {max(age)} s  (poll interval 300 s; stale after 900 s)")
print(f"errors seen (err,http): {errs or 'none'}")
