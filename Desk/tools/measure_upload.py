#!/usr/bin/env python3
"""A6 measurement: foreground app frame/flush/key latency while packages are
uploaded over Wi-Fi. Holds the serial port (time-limited), closes a [PERF]
window right before and right after a burst of uploads, and writes the raw
serial output to a log.

    DESK_HOST=192.168.0.104 python Desk/tools/measure_upload.py LOG [--uploads 10] [--app demo.counter]
"""
import argparse
import json
import os
import re
import sys
import threading
import time
import urllib.request

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import devtool  # noqa: E402
import mapk  # noqa: E402

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
HOST = os.environ.get("DESK_HOST", "c6desk.local")
TOKEN = None


def post(path, data=None, ctype="application/octet-stream"):
    global TOKEN
    if TOKEN is None:
        TOKEN = open(os.path.join(ROOT, "build", "desk_token")).read().strip()
    r = urllib.request.Request("http://%s%s" % (HOST, path), data=data or b"", method="POST",
                               headers={"X-Desk-Token": TOKEN, "Content-Type": ctype})
    t0 = time.time()
    try:
        with urllib.request.urlopen(r, timeout=30) as resp:
            body = resp.read()
    except urllib.error.HTTPError as e:
        body = e.read()
    return (time.time() - t0) * 1000, body


def analyze_input(text, uploads):
    expected = list(map(int, re.findall(r"\[host\] input start id=(\d+)", text)))
    acknowledged = list(map(int, re.findall(r"\[host\] input stop id=(\d+) acknowledged", text)))
    intervals, start = [], None
    compact_work = "[W] B " in text
    for line in text.splitlines():
        m = re.search(r"\[W\] B (\d+)", line) if compact_work else re.search(r"\[STORE\] receiving package .*t_ms=(\d+)", line)
        if m:
            start = int(m[1])
        m = re.search(r"\[W\] E (\d+) 1\b", line) if compact_work else re.search(r"\[STORE\] install .*: OK .*t_ms=(\d+)", line)
        if m and start is not None:
            intervals.append((start, int(m[1])))
            start = None
    # id, first, last, flush, count, worst. Include boundary-crossing batches
    # conservatively: their oldest event may precede upload, never hide its latency.
    batches = [tuple(map(int, m)) for m in re.findall(
        r"\[KEYLAT\].*id=(\d+) first_ms=(\d+) last_ms=(\d+) flush_ms=(\d+) count=(\d+) max_ms=(\d+)", text)]
    batches += [tuple(map(int, m)) for m in re.findall(r"\[K\] (\d+) (\d+) (\d+) (\d+) (\d+) (\d+)", text)]
    summaries = [tuple(map(int, m)) for m in re.findall(
        r"\[INPUT_TEST\].*id=(\d+) start_ms=(\d+) end_ms=(\d+) queued=(\d+) dropped=(\d+) remaining=(\d+)", text)]
    summaries += [tuple(map(int, m)) for m in re.findall(r"\[I\] [SC] (\d+) (\d+) (\d+) (\d+) (\d+) (\d+)", text)]
    ok = len(expected) == uploads and len(set(expected)) == uploads and acknowledged == expected and len(intervals) == uploads
    rows = []
    for ident, (lo, hi) in zip(expected, intervals):
        own = [b for b in batches if b[0] == ident]
        overlap = [b for b in own if b[2] >= lo and b[1] <= hi]
        summary = [s for s in summaries if s[0] == ident]
        received = sum(b[4] for b in own)
        worst = max((b[5] for b in overlap), default=-1)
        # Every upload needs multiple batches and input spanning all four quarters.
        covered = set()
        for b in overlap:
            for t in (max(lo, b[1]), min(hi, b[2])):
                covered.add(min(3, max(0, (t - lo) * 4 // max(1, hi - lo))))
        good = (len(summary) == 1 and len(overlap) >= 4 and len(covered) == 4 and worst <= 100
                and summary[0][3] == received and summary[0][4] == 0
                and summary[0][2] >= hi
                and min((b[1] for b in own), default=hi + 1000) <= lo + 50
                and max((b[2] for b in own), default=lo) >= hi - 25)
        ok = ok and good
        rows.append(dict(id=ident, batches=len(overlap), clicks=sum(b[4] for b in overlap),
                         received=received, queued=summary[0][3] if len(summary) == 1 else -1,
                         worst_ms=worst, quarters=len(covered), ok=good))
    if set(b[0] for b in batches) - set(expected) or len(summaries) != uploads:
        ok = False
    return dict(ok=bool(ok), uploads=rows)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("log")
    ap.add_argument("--uploads", type=int, default=10)
    ap.add_argument("--app", default="demo.counter")
    ap.add_argument("--input-stress", action="store_true", help="input-task clicks every 25 ms throughout each upload")
    ap.add_argument("--pkg", default=os.path.join(ROOT, "Desk", "test", "fixtures", "apps", "echo"))
    a = ap.parse_args()
    pkg = mapk.build(a.pkg)
    expected_id = mapk.parse(pkg)[0]["id"]
    s = devtool.open_port(devtool.default_port())
    out = open(a.log, "wb")
    stop = threading.Event()

    def reader():
        while not stop.is_set():
            d = s.read(512)
            if d:
                out.write(d)

    th = threading.Thread(target=reader, daemon=True)
    th.start()
    try:
        post("/api/apps/launch?id=" + a.app)
        time.sleep(3)
        s.write(b"p")  # close the idle window
        out.write(b"\n[host] window: idle before uploads\n")
        time.sleep(5)
        s.write(b"p")
        out.write(b"\n[host] window: uploads start\n")
        times = []
        t0 = time.time()
        for i in range(a.uploads):
            if a.input_stress:
                _, reply = post("/api/key?period_ms=25&count=400")
                info = json.loads(reply)
                if not info.get("ok") or not info.get("measurement"):
                    raise RuntimeError("input measurement was not accepted")
                measurement = info["measurement"]
                out.write(("\n[host] input start id=%d\n" % measurement).encode())
            else:
                post("/api/key?k=a&g=click")
            ms, body = post("/api/apps/install", pkg)
            installed = json.loads(body)
            if not installed.get("ok") or installed.get("id") != expected_id:
                raise RuntimeError("measurement install failed: " + str(installed.get("error")))
            times.append(ms)
            if a.input_stress:
                _, stopped = post("/api/key?measure_stop=1")
                if not json.loads(stopped).get("ok"):
                    raise RuntimeError("input stop was not accepted")
                out.write(("\n[host] input stop id=%d acknowledged\n" % measurement).encode())
            _, removed = post("/api/apps/uninstall?id=%s&keep_data=0" % expected_id)
            if not json.loads(removed).get("ok"):
                raise RuntimeError("measurement uninstall failed")
        span = time.time() - t0
        s.write(b"p")
        out.write(("\n[host] window: uploads end (%d uploads in %.1f s, upload avg %.0f ms max %.0f ms)\n" % (
            a.uploads, span, sum(times) / len(times), max(times))).encode())
        time.sleep(0.5)
    finally:
        stop.set()
        th.join(1)
        s.close()
        out.close()
    text = open(a.log, "rb").read().decode("utf-8", "replace")
    for line in text.splitlines():
        if line.startswith(("[PERF]", "[host]", "[PF]", "[PH]")):
            print(line)
    if a.input_stress:
        result = analyze_input(text, a.uploads)
        print("[INPUT_RESULT] " + json.dumps(result, sort_keys=True))
        if not result["ok"]:
            return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
