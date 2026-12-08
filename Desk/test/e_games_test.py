#!/usr/bin/env python3
"""Phase E device checks for the two default games (E2, injected keys).

  DESK_HOST=192.168.0.104 python Desk/test/e_games_test.py [--port /dev/cu.usbmodemXXXX]

Covers: built-ins installed on first boot (E8a), scripted play to game over
with the best score logged (E3 software path), [PERF] FPS while the phone
API polls status (E6/E7), launch/exit cycles without heap decline (E5),
an update (installed version + 1 patch, so a catalog-installed 1.1.0 is
not refused as a downgrade) keeping the best score (E4), uninstall + reinstall from
the package (E8b). Injected down..up does set input.held(); the real button
feel stays with the user (E3 hands-on).
Writes Desk/logs/e_games_serial_<stamp>.log and prints a summary.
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
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(HERE, "..", "tools"))
import api_test as a  # noqa: E402
import mapk  # noqa: E402

APPS = os.path.join(HERE, "..", "apps")
GAMES = (("desk.dino", "dino"), ("desk.plane", "plane"))
fails = 0


def check(name, ok, detail=""):
    global fails
    fails += 0 if ok else 1
    print("[%s] %s %s" % ("PASS" if ok else "FAIL", name, detail), flush=True)


def log_text():
    return a.req("GET", "/api/log")[1].get("log", "")


def launch(app_id):
    a.req("POST", "/api/apps/launch?id=" + app_id)
    return a.wait_state(app_id, ("running",), seconds=6)["app"]["state"] == "running"


def exit_app():
    a.key("b", "L")
    a.wait_state("", (), seconds=6)
    time.sleep(1.1)


def play(seconds, tap_every=0.45):
    """Start the game and tap A until the time is up (games restart after game over)."""
    end = time.time() + seconds
    a.key("a", "d"); a.key("a", "u")
    while time.time() < end:
        time.sleep(tap_every)
        a.key("a", "d"); a.key("a", "u")


def bumped_package(src_dir, version):
    tmp = tempfile.mkdtemp(prefix="desk_e_")
    dst = os.path.join(tmp, os.path.basename(src_dir))
    shutil.copytree(src_dir, dst)
    meta = json.load(open(os.path.join(dst, "app.json")))
    meta["version"] = version
    json.dump(meta, open(os.path.join(dst, "app.json"), "w"))
    data = mapk.build(dst)
    shutil.rmtree(tmp)
    return data


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--port", default=None)
    args = ap.parse_args()
    port = args.port or sorted(p for p in os.listdir("/dev") if p.startswith("cu.usbmodem"))[0]
    port = port if port.startswith("/dev/") else "/dev/" + port
    stamp = time.strftime("%Y%m%d_%H%M%S")
    serial_log = "Desk/logs/e_games_serial_%s.log" % stamp
    cap = subprocess.Popen([sys.executable, "SelfTest/tools/serial_capture.py", port, serial_log, "--no-reset",
                            "--seconds", "420"], stdout=subprocess.DEVNULL)
    time.sleep(1)
    try:
        apps = a.req("GET", "/api/apps")[1]
        apps = apps.get("apps", apps) if isinstance(apps, dict) else apps
        ids = {x.get("id"): x for x in apps}
        for app_id, _ in GAMES:
            check("built-in %s installed" % app_id, app_id in ids, str(ids.get(app_id, {}).get("version")))

        # E3/E6/E7: play each game 25 s while a "phone" polls status at 4 Hz.
        stop = threading.Event()
        polls = [0]

        def poller():
            while not stop.is_set():
                a.req("GET", "/api/status", timeout=5)
                polls[0] += 1
                time.sleep(0.25)

        for app_id, _ in GAMES:
            check("launch %s" % app_id, launch(app_id))
            stop.clear()
            th = threading.Thread(target=poller, daemon=True)
            th.start()
            play(25)
            a.key("b", "c"); time.sleep(1.0)   # pause
            s = a.status()
            check("%s still running after play (paused in-game)" % app_id, s["app"]["id"] == app_id
                  and s["app"]["state"] == "running", str(s["app"]))
            a.key("b", "c"); time.sleep(0.5)   # resume
            stop.set(); th.join(timeout=6)
            exit_app()
            check("%s exited by B hold" % app_id, a.status()["app"]["id"] == "")
            # the app log keeps only 16 lines, so look right after each game
            overs = re.findall(r"%s.*?over score=(\d+)" % re.escape(app_id), log_text())
            check("%s reached game over and logged the score" % app_id, len(overs) > 0, "overs=%d" % len(overs))

        # E5: 10 launch/exit cycles per game, free heap after exit.
        frees = []
        for i in range(10):
            for app_id, _ in GAMES:
                launch(app_id)
                time.sleep(1.5)
                exit_app()
                frees.append(a.status()["heap"]["free"])
        n = len(frees)
        mx, my = (n - 1) / 2, sum(frees) / n
        slope = sum((x - mx) * (y - my) for x, y in enumerate(frees)) / sum((x - mx) ** 2 for x in range(n))
        print("[MEASURE] free after exit: " + " ".join(map(str, frees)))
        check("20 launch/exit cycles: heap back to baseline (+-1 KB)", abs(frees[-1] - frees[0]) <= 1024,
              "%d -> %d" % (frees[0], frees[-1]))
        check("20 launch/exit cycles: no downward trend (> -8 B/cycle)", slope > -8, "%+.1f B/cycle" % slope)

        # E4: update dino to the next patch version and keep the best score.
        cur = [int(x) for x in str(ids.get("desk.dino", {}).get("version", "1.0.0")).split(".")]
        new_ver = "%d.%d.%d" % (cur[0], cur[1], cur[2] + 1)
        inits = re.findall(r"desk\.dino.*?best (\d+)", log_text())   # init lines of the 20 cycles
        best_before = int(inits[-1]) if inits else None
        c, j, _ = a.req("POST", "/api/apps/install", bumped_package(os.path.join(APPS, "dino"), new_ver))
        check("update desk.dino to " + new_ver, c == 200, "%d %s" % (c, j))
        launch("desk.dino")
        time.sleep(1.5)
        exit_app()
        bests = re.findall(r"desk\.dino.*?best (\d+)", log_text())
        check("best score kept after update", bool(best_before) and bests and int(bests[-1]) == best_before,
              "before=%s after=%s" % (best_before, bests[-1] if bests else None))

        # E8b: uninstall the plane (drop data) and reinstall it from its package.
        a.uninstall("desk.plane")
        check("plane uninstalled", "desk.plane" not in [x["id"] for x in a.req("GET", "/api/apps")[1].get("apps", [])])
        c, j, _ = a.req("POST", "/api/apps/install", mapk.build(os.path.join(APPS, "plane")))
        check("plane reinstalled from package", c == 200, "%d %s" % (c, j))
        check("reinstalled plane launches", launch("desk.plane"))
        time.sleep(1.5)
        exit_app()
        print("[MEASURE] status polls during play: %d" % polls[0])
    finally:
        cap.terminate()
        cap.wait(timeout=5)

    perf = [l for l in open(serial_log, errors="ignore") if "[PERF] desk." in l]
    for app_id, _ in GAMES:
        fps = [float(m.group(1)) for l in perf if app_id in l for m in [re.search(r"fps=([\d.]+)", l)] if m]
        for l in [l for l in perf if app_id in l][:6]:
            print("  " + l.strip())
        check("%s >= 25 FPS in every 5 s window while polled" % app_id, fps and min(fps) >= 25,
              "fps=%s" % fps)
    print("serial: " + serial_log)
    print("[e_games] END %s" % ("all checks passed" if not fails else "%d failed" % fails), flush=True)
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
