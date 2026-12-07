#!/usr/bin/env python3
"""H8 repeated fault-scenario run (E3): the existing api_test negative groups,
back to back, N rounds, with heap/uptime tracked between rounds.

  DESK_HOST=192.168.0.104 ~/.venvs/esp32-c6/bin/python Desk/test/h8_fault_repeat.py [--rounds 20] [--port ...]

One round = api_test.t_bad_scripts (syntax error, runtime error, endless loop,
pcall loop, Lua memory exhaustion, huge string, pattern bomb) +
t_bad_packages (incompatible API, checksum, illegal path, 300 KB upload,
garbage, oversized manifest, upload cut off half way) + t_storage_isolation
(per-app store, 1 KB quota refusal, update keeps data). Criteria, fixed in
05_TESTING.md before the run:
  1. every check of every round passes;
  2. no reset: uptime strictly increasing between rounds, reset reason
     unchanged, no [BOOT]/Guru Meditation in the serial capture;
  3. idle free heap after each round: last within 2 KB of the first, and
     least-squares slope > -16 B/round;
  4. min_free never below 60 KB;
  5. serial capture complete ([PF] sequence contiguous, if any windows).
Writes Desk/logs/h8_fault_<stamp>/ (serial.log, rounds.jsonl, result.txt).
"""
import argparse
import json
import os
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", ".."))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(ROOT, "Desk", "tools"))
import api_test as a  # noqa: E402
import h9_fps_analysis as fps  # noqa: E402

GROUPS = ("bad_scripts", "bad_packages", "storage")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--rounds", type=int, default=20)
    ap.add_argument("--port", default=None)
    args = ap.parse_args()
    port = args.port or "/dev/" + sorted(p for p in os.listdir("/dev") if p.startswith("cu.usbmodem"))[0]
    out = os.path.join(ROOT, "Desk", "logs", "h8_fault_" + time.strftime("%Y%m%d_%H%M%S"))
    os.makedirs(out)
    lines = []

    def emit(s):
        print(s, flush=True)
        lines.append(s)

    cap = subprocess.Popen([sys.executable, os.path.join(ROOT, "SelfTest", "tools", "serial_capture.py"), port,
                            os.path.join(out, "serial.log"), "--no-reset", "--seconds", str(args.rounds * 120 + 300)],
                           stdout=subprocess.DEVNULL)
    time.sleep(1)
    rounds_f = open(os.path.join(out, "rounds.jsonl"), "w")
    s0 = a.status()
    emit("[H8] host %s fw %s ota %s uptime %d reset '%s' rounds %d groups %s" % (
        a.HOST, s0["fw"], s0.get("ota"), s0["uptime_s"], s0["boot"]["reason"], args.rounds, ",".join(GROUPS)))
    if s0["app"]["id"]:
        a.key("b", "L")
        a.wait_state("", (), seconds=10)
    frees, min_free, ups = [], 1 << 30, [s0["uptime_s"]]
    round_fail = []
    error = None
    t_start = time.time()
    try:
        for n in range(1, args.rounds + 1):
            before = len(a.RESULTS)
            t0 = time.time()
            for g in GROUPS:
                a.TESTS[g]()
            time.sleep(1.5)
            s = a.status()
            res = a.RESULTS[before:]
            failed = [r[0] for r in res if not r[1]]
            frees.append(s["heap"]["free"])
            min_free = min(min_free, s["heap"]["min_free"])
            ups.append(s["uptime_s"])
            round_fail.append(len(failed))
            rec = {"round": n, "checks": len(res), "failed": failed, "free": s["heap"]["free"],
                   "min_free": s["heap"]["min_free"], "max_alloc": s["heap"]["max_alloc"],
                   "uptime_s": s["uptime_s"], "reset": s["boot"]["reason"], "secs": round(time.time() - t0, 1)}
            rounds_f.write(json.dumps(rec) + "\n")
            rounds_f.flush()
            emit("[H8] round %d: %d/%d checks, free %d min_free %d uptime %d (%.0f s)%s" % (
                n, len(res) - len(failed), len(res), rec["free"], rec["min_free"], rec["uptime_s"], rec["secs"],
                "  FAILED: " + "; ".join(failed) if failed else ""))
    except Exception as exc:  # noqa: BLE001 - an abort is a failure, recorded below
        error = repr(exc)
        emit("[H8] aborted: " + error)
    finally:
        time.sleep(2)
        cap.terminate()
        try:
            cap.wait(timeout=10)
        except subprocess.TimeoutExpired:
            cap.kill()
            cap.wait(timeout=5)
            error = error or "serial capture did not terminate"
    s1 = {}
    try:
        s1 = a.status()
    except Exception as exc:  # noqa: BLE001
        error = error or repr(exc)
    ser = open(os.path.join(out, "serial.log"), errors="ignore").read()
    fsc = fps.score(ser)
    k = len(frees)
    slope = 0.0
    if k > 2:
        mx, my = (k - 1) / 2, sum(frees) / k
        slope = sum((x - mx) * (y - my) for x, y in enumerate(frees)) / sum((x - mx) ** 2 for x in range(k))
    total = len(a.RESULTS)
    failed_total = sum(1 for r in a.RESULTS if not r[1])
    checks = [
        ("all rounds completed without an exception", error is None and k == args.rounds,
         "%d/%d rounds%s" % (k, args.rounds, "; " + error if error else "")),
        ("every check of every round passed", failed_total == 0 and total > 0,
         "%d/%d checks, rounds with failures: %d" % (total - failed_total, total, sum(1 for f in round_fail if f))),
        ("no reset (uptime increasing, reason unchanged, no BOOT/panic in serial)",
         all(b > a_ for a_, b in zip(ups, ups[1:])) and s1.get("boot", {}).get("reason") == s0["boot"]["reason"]
         and "[BOOT]" not in ser and "Guru Meditation" not in ser,
         "uptime %d -> %s" % (s0["uptime_s"], s1.get("uptime_s"))),
        ("idle heap after rounds: last within 2 KB of first", k > 1 and abs(frees[-1] - frees[0]) <= 2048,
         "%s -> %s" % (frees[0] if frees else None, frees[-1] if frees else None)),
        ("idle heap after rounds: slope > -16 B/round", k > 2 and slope > -16, "%+.1f B/round over %d" % (slope, k)),
        ("min_free never below 60 KB", min_free >= 60 * 1024, "%d" % min_free),
        ("serial capture complete (paired PF/PERF, contiguous; no PF means unproven)", fsc["capture_complete"],
         "%d bytes, %d gap(s)" % (len(ser), len(fsc["pf_gaps"]))),
    ]
    emit("[H8] duration %.0f s; free after rounds: %s" % (time.time() - t_start, " ".join(map(str, frees))))
    passed = 0
    for name, ok, detail in checks:
        passed += bool(ok)
        emit("[%s] %s %s" % ("PASS" if ok else "FAIL", name, detail))
    emit("[H8] END passed=%d expected=%d  (%s)" % (passed, len(checks), os.path.relpath(out, ROOT)))
    open(os.path.join(out, "result.txt"), "w").write("\n".join(lines) + "\n")
    return 0 if passed == len(checks) else 1


if __name__ == "__main__":
    sys.exit(main())
