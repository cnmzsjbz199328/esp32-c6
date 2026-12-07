#!/usr/bin/env python3
"""Phone API latency while a slow but legal app runs (R-H-HTTP, E2).

  DESK_HOST=192.168.0.104 ~/.venvs/esp32-c6/bin/python Desk/test/h_busy_latency_test.py \
      [--tag NAME] [--port /dev/cu.usbmodemXXXX | --no-serial] [--polls 60]

Steps: 10 idle GET /api/status (baseline, no app); install and launch
test.busy (fixtures/apps/busy_ok: ~150 ms of update() work per frame, under
the 250 ms callback budget); after it reports "running", issue --polls
consecutive GET /api/status (each request starts right after the previous
answer, 10 s client timeout) and record every round trip; exit with B hold
and uninstall.

Pass: p95 < 500 ms and no timeout/error among the busy polls, the app
reports a window update average >= 100 ms before and during every poll, it is
still running at the end of the polls, the device did not restart. Any
exception is recorded as a FAIL line before the log is written.
Writes Desk/logs/h_busy_<tag>_<stamp>.txt (every sample) and, unless
--no-serial, a listen-only serial capture h_busy_<tag>_serial_<stamp>.log.
"""
import argparse
import json
import math
import os
import socket
import subprocess
import sys
import time
import urllib.error
import urllib.request

HERE = os.path.dirname(os.path.abspath(__file__))
DESK = os.path.dirname(HERE)
ROOT = os.path.dirname(DESK)
sys.path.insert(0, HERE)
import api_test as a  # noqa: E402

CLIENT_TIMEOUT_S = 10.0
P95_LIMIT_MS = 500.0
results = []
out_lines = []


def emit(line):
    print(line, flush=True)
    out_lines.append(line)


def check(name, ok, detail=""):
    results.append((name, bool(ok)))
    emit("[%s] %s %s" % ("PASS" if ok else "FAIL", name, detail))
    return ok


def timed_status():
    """One GET /api/status: (ms, http_code or None, json or error text)."""
    r = urllib.request.Request("http://%s/api/status" % a.HOST, headers={"X-Desk-Token": a.TOKEN})
    t0 = time.monotonic()
    try:
        with urllib.request.urlopen(r, timeout=CLIENT_TIMEOUT_S) as resp:
            body = resp.read()
            code = resp.status
        ms = (time.monotonic() - t0) * 1000
        return ms, code, json.loads(body or b"{}")
    except urllib.error.HTTPError as e:
        return (time.monotonic() - t0) * 1000, e.code, "http %d" % e.code
    except (urllib.error.URLError, socket.timeout, TimeoutError, ConnectionError, ValueError) as e:
        return (time.monotonic() - t0) * 1000, None, "%s: %s" % (type(e).__name__, e)


def pct(sorted_vals, p):
    """Nearest-rank percentile (p in 0..100) of an ascending list."""
    if not sorted_vals:
        return float("nan")
    k = max(1, math.ceil(p / 100.0 * len(sorted_vals)))
    return sorted_vals[k - 1]


def poll_series(label, n):
    samples = []
    for i in range(n):
        ms, code, body = timed_status()
        ok = code == 200 and isinstance(body, dict)
        app = body.get("app", {}) if ok else {}
        samples.append({"i": i, "ms": round(ms, 1), "code": code, "ok": ok,
                        "app": app.get("id", ""), "state": app.get("state", ""),
                        "fps10": app.get("fps10"), "update_us": app.get("update_us"),
                        "uptime_s": body.get("uptime_s") if ok else None,
                        "err": "" if ok else str(body)[:120]})
        emit("[SAMPLE] %s %02d %7.1f ms code=%s app=%s/%s fps10=%s upd_us=%s%s" % (
            label, i, ms, code, app.get("id", ""), app.get("state", ""), app.get("fps10"),
            app.get("update_us"), "" if ok else " err=" + str(body)[:80]))
    return samples


def summarize(label, samples):
    ok = sorted(s["ms"] for s in samples if s["ok"])
    bad = [s for s in samples if not s["ok"]]
    emit("[STATS] %s n=%d ok=%d failed=%d min=%.0f median=%.0f p95=%.0f max=%.0f ms" % (
        label, len(samples), len(ok), len(bad), ok[0] if ok else float("nan"), pct(ok, 50),
        pct(ok, 95), ok[-1] if ok else float("nan")))
    return ok, bad


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--tag", default="run")
    ap.add_argument("--port", default=None)
    ap.add_argument("--no-serial", action="store_true")
    ap.add_argument("--polls", type=int, default=60)
    args = ap.parse_args()
    stamp = time.strftime("%Y%m%d_%H%M%S")
    out_path = os.path.join(DESK, "logs", "h_busy_%s_%s.txt" % (args.tag, stamp))
    cap = None
    if not args.no_serial:
        port = args.port or "/dev/" + sorted(p for p in os.listdir("/dev") if p.startswith("cu.usbmodem"))[0]
        serial_log = os.path.join(DESK, "logs", "h_busy_%s_serial_%s.log" % (args.tag, stamp))
        cap = subprocess.Popen([sys.executable, os.path.join(ROOT, "SelfTest", "tools", "serial_capture.py"),
                                port, serial_log, "--no-reset", "--seconds", "900"], stdout=subprocess.DEVNULL)
        time.sleep(1)
        emit("[h_busy] serial %s" % os.path.relpath(serial_log, ROOT))
    try:
        s0 = a.status()
        emit("[h_busy] host %s fw %s ota %s uptime %d s reset '%s' stamp %s" % (
            a.HOST, s0["fw"], s0.get("ota"), s0["uptime_s"], s0["boot"]["reason"], stamp))
        if s0["app"]["id"]:
            a.key("b", "L")
            a.wait_state("", (), seconds=15)

        idle = poll_series("idle", 10)
        summarize("idle", idle)

        c, j, ms = a.install(a.build("busy_ok"))
        check("install test.busy", c == 200, "%d %s %.0f ms" % (c, j.get("message", j.get("error")), ms))
        a.req("POST", "/api/apps/launch?id=test.busy")
        s = a.wait_state("test.busy", ("running",), seconds=20)
        check("test.busy running", s["app"]["id"] == "test.busy" and s["app"]["state"] == "running", str(s["app"]))
        # /api/status reports 5 s window averages (0 until the first window closes):
        # wait until it shows the ~150 ms updates, then measure.
        t_wait = time.monotonic()
        upd0 = 0
        while time.monotonic() - t_wait < 20:
            ms_, code_, body_ = timed_status()
            upd0 = body_.get("app", {}).get("update_us") or 0 if code_ == 200 and isinstance(body_, dict) else 0
            if upd0 >= 100000:
                break
            time.sleep(0.5)
        check("app busy before measuring (window update avg >= 100 ms)", upd0 >= 100000,
              "update_us=%d after %.1f s" % (upd0, time.monotonic() - t_wait))

        busy = poll_series("busy", args.polls)
        ok, bad = summarize("busy", busy)
        p95 = pct(ok, 95)
        check("busy polls: no timeout or error (%d s client timeout)" % CLIENT_TIMEOUT_S, not bad,
              "; ".join("#%d %s" % (b["i"], b["err"]) for b in bad[:5]))
        check("busy polls: p95 < %.0f ms" % P95_LIMIT_MS, ok and p95 < P95_LIMIT_MS, "p95=%.0f ms" % p95)
        upd = [b["update_us"] or 0 for b in busy if b["ok"] and b["app"] == "test.busy"]
        heavy = sum(1 for u in upd if u >= 100000)
        check("app busy during every poll (update avg >= 100 ms)", upd and heavy == len(upd) == args.polls,
              "%d/%d polls, update_us %s..%s" % (heavy, len(upd), min(upd) if upd else None,
                                                 max(upd) if upd else None))
        last = [b for b in busy if b["ok"]][-1:] or [{"app": "", "state": ""}]
        check("test.busy still running at the last poll", last[0]["app"] == "test.busy"
              and last[0]["state"] == "running", "%s/%s" % (last[0]["app"], last[0]["state"]))

        t0 = time.monotonic()
        a.key("b", "L")
        s = a.wait_state("", (), seconds=20)
        check("B hold exits test.busy", s["app"]["id"] == "", "%.1f s" % (time.monotonic() - t0))
        c, j, _ = a.uninstall("test.busy")
        check("uninstall test.busy", c == 200, "%d %s" % (c, j))
        after = poll_series("after", 5)
        summarize("after", after)

        s1 = a.status()
        check("device did not restart", s1["uptime_s"] > s0["uptime_s"] and
              s1["boot"]["reason"] == s0["boot"]["reason"], "uptime %d -> %d" % (s0["uptime_s"], s1["uptime_s"]))
    except Exception as exc:  # noqa: BLE001 - any abort is a recorded failure, never a silent pass
        check("run completed without an exception", False, repr(exc)[:200])
    finally:
        if cap:
            time.sleep(1)
            cap.terminate()
            cap.wait(timeout=5)
        passed = sum(1 for _, ok in results if ok)
        emit("[h_busy] END passed=%d expected=%d" % (passed, len(results)))
        with open(out_path, "w") as f:
            f.write("\n".join(out_lines) + "\n")
        print("log: " + os.path.relpath(out_path, ROOT))
    return 0 if all(ok for _, ok in results) else 1


if __name__ == "__main__":
    sys.exit(main())
