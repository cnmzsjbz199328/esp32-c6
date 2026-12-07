#!/usr/bin/env python3
"""H9 formal continuous run (E3): >= 60 min of network + timer + app switching +
games + install/update on the real board, judged by criteria fixed in advance
(Desk/docs/05_TESTING.md). Also covers H6 (alarm over a running game) and H7.

  DESK_HOST=192.168.0.104 python Desk/tools/e3_run.py [--minutes 65] [--port /dev/cu.usbmodemXXXX]

Writes Desk/logs/h9_e3_<stamp>/ (serial.log, status.csv, rounds.jsonl, result.json)
and prints "[E3] END passed=N expected=N".
"""
import argparse
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import threading
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", ".."))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(HERE, "..", "test"))
import api_test as a  # noqa: E402
import mapk  # noqa: E402

GAMES = ("desk.dino", "desk.plane")


def counter_pkg(version):
    d = tempfile.mkdtemp(prefix="desk_e3_")
    dst = os.path.join(d, "counter")
    shutil.copytree(os.path.join(HERE, "..", "apps", "counter"), dst)
    m = json.load(open(os.path.join(dst, "app.json")))
    m["version"] = version
    m["id"] = "test.e3counter"
    json.dump(m, open(os.path.join(dst, "app.json"), "w"))
    data = mapk.build(dst)
    shutil.rmtree(d)
    return data


class Poller(threading.Thread):
    """1 Hz /api/status into status.csv; counts failures and uptime regressions."""

    def __init__(self, path):
        super().__init__(daemon=True)
        self.f = open(path, "w")
        self.f.write("t,uptime_s,free,min_free,max_alloc,net,screen,app,app_state,timer_state\n")
        self.stop = threading.Event()
        self.fail = 0
        self.n = 0
        self.connected = 0
        self.uptime_back = 0
        self.last_up = -1
        self.min_free = 1 << 30

    def run(self):
        while not self.stop.is_set():
            try:
                c, s, _ = a.req("GET", "/api/status", timeout=5)
                if c != 200:
                    raise RuntimeError(c)
                self.n += 1
                up = s["uptime_s"]
                if up < self.last_up:
                    self.uptime_back += 1
                self.last_up = up
                self.connected += s["net"]["state"] == "connected"
                self.min_free = min(self.min_free, s["heap"]["min_free"])
                self.f.write("%.1f,%d,%d,%d,%d,%s,%s,%s,%s,%s\n" % (
                    time.time(), up, s["heap"]["free"], s["heap"]["min_free"], s["heap"]["max_alloc"],
                    s["net"]["state"], s.get("screen"), s["app"]["id"], s["app"]["state"], s["timer"]["state"]))
                self.f.flush()
            except Exception:  # noqa: BLE001 - every failure counts
                self.fail += 1
            time.sleep(1.0)


def play(app_id, seconds, tap=0.45):
    a.req("POST", "/api/apps/launch?id=" + app_id)
    st = a.wait_state(app_id, ("running",), seconds=6)["app"]["state"]
    end = time.time() + seconds
    a.key("a", "d"); a.key("a", "u")
    while time.time() < end:
        time.sleep(tap)
        a.key("a", "d"); a.key("a", "u")
    return st == "running"


def exit_app():
    a.key("b", "L")
    a.wait_state("", (), seconds=6)
    time.sleep(1.2)
    return a.status()


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--minutes", type=float, default=65)
    ap.add_argument("--port", default=None)
    args = ap.parse_args()
    port = args.port or "/dev/" + sorted(p for p in os.listdir("/dev") if p.startswith("cu.usbmodem"))[0]
    out = os.path.join(ROOT, "Desk", "logs", ("h9_e3_" if args.minutes >= 60 else "h9_preflight_") + time.strftime("%Y%m%d_%H%M%S"))
    os.makedirs(out)
    print("[E3] evidence: " + out, flush=True)
    orig = a.req("GET", "/api/settings")[1]
    orig = orig.get("settings", orig)
    s0 = a.status()
    if s0["timer"]["state"] != "idle" or s0["app"]["id"]:
        raise RuntimeError("E3 requires an idle timer and no foreground app")
    cap = subprocess.Popen([sys.executable, os.path.join(ROOT, "SelfTest", "tools", "serial_capture.py"), port,
                            os.path.join(out, "serial.log"), "--no-reset", "--seconds", str(int(args.minutes * 60 + 600))],
                           stdout=subprocess.DEVNULL)
    time.sleep(1)
    poll = Poller(os.path.join(out, "status.csv"))
    poll.start()
    rounds = open(os.path.join(out, "rounds.jsonl"), "w")
    t_end = time.time() + args.minutes * 60
    api_fail = 0
    frees = []
    alarm_ok = 0
    install_ok = 0
    n = 0
    all_launch_ok = True
    a.req("POST", "/api/settings", {"countdown_s": 30})
    run_error = None
    try:
        while time.time() < t_end:
            n += 1
            r = {"round": n, "t": time.time()}
            # 1) dino with a 30 s countdown that fires during play (H6: alarm over a running game)
            a.req("POST", "/api/timer?action=countdown")
            a.req("POST", "/api/timer?action=start")
            ok = play(GAMES[0], 24)   # stop tapping before the alarm: A/B would dismiss it
            time.sleep(10)            # countdown fires ~30 s after start while the game is up
            s = a.status()
            r["alarm_seen"] = (s["timer"]["state"] == "alarm" and s.get("screen") == "timer_alarm"
                               and s["app"]["id"] == GAMES[0] and s["app"]["state"] == "paused")
            a.req("POST", "/api/timer?action=ack")
            time.sleep(1.2)
            s = a.status()
            r["resumed"] = s["app"]["id"] == GAMES[0] and s["app"]["state"] == "running"
            alarm_ok += r["alarm_seen"] and r["resumed"]
            a.key("b", "c"); time.sleep(0.6); a.key("b", "c")  # in-game pause/resume
            r["dino_exit_free"] = exit_app()["heap"]["free"]
            # 2) plane 30 s while an install/update runs (A6 concurrency)
            ok &= play(GAMES[1], 5)
            c, j, _ = a.req("POST", "/api/apps/install", counter_pkg("1.0.%d" % (n + 1)))
            r["install"] = c
            install_ok += c == 200
            api_fail += c != 200
            time.sleep(25)
            r["plane_exit_free"] = exit_app()["heap"]["free"]
            # 3) clock + settings pages, uninstall keeping data every other round
            a.key("a", "c"); time.sleep(1.5); a.key("b", "L"); time.sleep(1.2)
            if n % 2 == 0:
                c, _, _ = a.req("POST", "/api/apps/uninstall?id=test.e3counter&keep_data=1")
                api_fail += c != 200
                r["uninstall"] = c
            all_launch_ok &= ok
            r["launch_ok"] = ok
            frees.append(r["plane_exit_free"])
            rounds.write(json.dumps(r) + "\n")
            rounds.flush()
            print("[E3] round %d: alarm %s resumed %s install %s free %d" % (
                n, r["alarm_seen"], r["resumed"], r["install"], r["plane_exit_free"]), flush=True)
    except Exception as exc:
        run_error = repr(exc)
        api_fail += 1
        print("[E3] aborted: " + run_error, flush=True)
    finally:
        poll.stop.set()
        poll.join(timeout=5)
        for path, body in [("/api/timer?action=cancel", None),
                           ("/api/settings", {"countdown_s": orig.get("countdown_s", 300)}),
                           ("/api/apps/uninstall?id=test.e3counter&keep_data=0", None)]:
            try:
                a.req("POST", path, body, timeout=5)
            except Exception as exc:
                print("[E3] cleanup failed: " + repr(exc), flush=True)
        time.sleep(2)
        cap.terminate()
        cap.wait(timeout=10)

    ser = open(os.path.join(out, "serial.log"), errors="ignore").read()
    perf = [float(m) for m in re.findall(r"\[PERF\] desk\.\w+ fps=([\d.]+)", ser)]
    k = len(frees)
    slope = 0.0
    if k > 2:
        mx, my = (k - 1) / 2, sum(frees) / k
        slope = sum((x - mx) * (y - my) for x, y in enumerate(frees)) / sum((x - mx) ** 2 for x in range(k))
    try:
        s1 = a.status()
    except Exception as exc:
        run_error = run_error or repr(exc)
        api_fail += 1
        s1 = {"uptime_s": s0["uptime_s"]}
    checks = [
        ("ran >= 60 min", s1["uptime_s"] - s0["uptime_s"] >= 3600, "%d s" % (s1["uptime_s"] - s0["uptime_s"])),
        ("no reset (uptime monotonic, no BOOT/panic in serial)", poll.uptime_back == 0 and "[BOOT]" not in ser
         and "Guru Meditation" not in ser and s1["uptime_s"] > s0["uptime_s"], "uptime_back=%d" % poll.uptime_back),
        ("status polls all answered", poll.fail == 0, "%d failed of %d" % (poll.fail, poll.n + poll.fail)),
        ("Wi-Fi connected >= 99% of polls", poll.n and poll.connected >= 0.99 * poll.n, "%d/%d" % (poll.connected, poll.n)),
        ("API actions all succeeded", api_fail == 0, "%d failed" % api_fail),
        ("every round: alarm over the game and the game resumed", n > 0 and alarm_ok == n, "%d/%d" % (alarm_ok, n)),
        ("every round: install/update during play", n > 0 and install_ok == n and all_launch_ok, "%d/%d" % (install_ok, n)),
        ("heap after exit: last within 2 KB of first", k > 1 and abs(frees[-1] - frees[0]) <= 2048,
         "%s -> %s" % (frees[0] if frees else None, frees[-1] if frees else None)),
        ("heap after exit: slope > -16 B/round", k > 2 and slope > -16, "%+.1f B/round over %d rounds" % (slope, k)),
        ("min_free never below 60 KB", poll.n > 0 and poll.min_free >= 60 * 1024, "%d" % poll.min_free),
        ("game FPS: >= 95% of 5 s windows at >= 25 FPS", perf and sum(f >= 25 for f in perf) >= 0.95 * len(perf),
         "%d/%d windows, min %.1f" % (sum(f >= 25 for f in perf), len(perf), min(perf) if perf else 0)),
    ]
    passed = 0
    for name, ok, detail in checks:
        passed += bool(ok)
        print("[%s] %s %s" % ("PASS" if ok else "FAIL", name, detail), flush=True)
    json.dump({"error": run_error, "rounds": n, "checks": [{"name": c[0], "ok": bool(c[1]), "detail": c[2]} for c in checks],
               "fps_windows": perf, "frees": frees}, open(os.path.join(out, "result.json"), "w"), indent=1)
    print("[E3] END passed=%d expected=%d  (%s)" % (passed, len(checks), out), flush=True)
    return 0 if passed == len(checks) else 1


if __name__ == "__main__":
    sys.exit(main())
