#!/usr/bin/env python3
"""E3 stability run for SelfTest: long, unattended, over serial only.

Each cycle: card actions (SD retry, Wi-Fi rescan, LED chase, backlight 50 %),
back to Overview, a full rerun of all tests, then the 120-step smoke test.
Watches for resets (ROM banner "ESP-ROM" / "rst:"), crashes ("Guru
Meditation", "abort()", "panic"), smoke failures, and the heap trend from
"[MEM] now" lines. Never resets the chip itself; bounded by --minutes plus a
hard deadline.

    python SelfTest/tools/stability_run.py <PORT> SelfTest/logs/e3_stability_<ts>.log --minutes 60
    python SelfTest/tools/stability_run.py --analyze <log> [--minutes 60]   # verdict for an existing log
The verdict is computed from the whole log (evaluate()): exit 0 = PASS,
2 = PASS-SHORT (all stability checks pass but the run was shorter than
--minutes), 1 = FAIL.
"""
import argparse
import os
import re
import signal
import sys
import time

import serial

# Resets, crashes, and the task watchdog (which can warn without resetting).
CRASH = re.compile(rb"ESP-ROM|rst:0x|Guru Meditation|abort\(\)|panic|Backtrace|task_wdt|Task watchdog")


def open_port(port):
    s = serial.Serial()
    s.port, s.baudrate, s.timeout, s.write_timeout = port, 115200, 0.05, 1.0
    s.dtr, s.rts = True, False  # (1,1)->(1,0)->(0,0): never RTS-only, so no reset on open
    s.open()
    s.dtr = False
    return s


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("port")
    ap.add_argument("log")
    ap.add_argument("--minutes", type=float, default=60.0)
    ap.add_argument("--min-reruns", type=int, default=30)
    a = ap.parse_args()

    def bail(*_):
        sys.stderr.write("[stability] hard deadline hit\n")
        os._exit(3)
    signal.signal(signal.SIGALRM, bail)
    signal.alarm(int(a.minutes * 60) + 300)

    s = open_port(a.port)
    log = open(a.log, "wb")
    buf = b""
    t0 = time.time()

    def note(msg):
        line = f"[stability +{time.time() - t0:7.1f}s] {msg}\n"
        log.write(line.encode())
        log.flush()
        sys.stdout.write(line)
        sys.stdout.flush()

    def pump(seconds, until=None):
        """Read for up to `seconds`; return True if `until` was seen."""
        nonlocal buf
        end = time.time() + seconds
        seen = b""
        while time.time() < end:
            b = s.read(8192)
            if not b:
                continue
            log.write(b)
            log.flush()
            buf = (buf + b)[-65536:]
            seen += b
            if until and until in seen:
                return True
        return False

    def send(cmd):
        s.write(cmd.encode())
        log.write(f"\n[host] sent {cmd!r} at +{time.time() - t0:.1f}s\n".encode())

    cycles = reruns = smoke_ok = smoke_bad = 0
    mem = []
    note(f"start, {a.minutes} min")
    send("o")
    pump(1.0)
    while time.time() - t0 < a.minutes * 60:
        cycles += 1
        for cmd, wait in (("4e", 4.0), ("5e", 5.0), ("7e", 2.0), ("1e", 1.0), ("o", 0.5)):
            send(cmd)
            pump(wait)
        send("r")
        if pump(30.0, b"overview after"):
            reruns += 1
        else:
            note(f"cycle {cycles}: rerun did not reach Overview in 30 s")
        send("t")
        got = pump(60.0, b"[MEM] now")
        tail = buf[-2000:]
        m = re.findall(rb"\[SMOKE\] END passed=(\d+) expected=(\d+)", tail)
        if got and m and m[-1][0] == m[-1][1]:
            smoke_ok += 1
        else:
            smoke_bad += 1
            note(f"cycle {cycles}: smoke not clean ({m[-1] if m else 'no END line'})")
        mm = re.findall(rb"\[MEM\] now\s+free=(\d+) max_alloc=(\d+) min_free=(\d+)", tail)
        if mm:
            mem.append(tuple(int(x) for x in mm[-1]))
        if CRASH.search(buf):
            note("RESET/CRASH signature seen, stopping")
            break
        if cycles % 10 == 0 and mem:
            note(f"cycle {cycles}: reruns={reruns} smoke ok/bad={smoke_ok}/{smoke_bad} mem(free,max,min)={mem[-1]}")
    s.reset_output_buffer()
    s.close()
    log.close()
    # The verdict always comes from the whole log, so a live run and a later
    # `--analyze` of the same log can never disagree.
    sys.exit(report(evaluate(open(a.log, "rb").read(), a.minutes, a.min_reruns), a.log, append=True))


# ---- verdict from a log -----------------------------------------------------------------
# Criteria (03_TESTING.md, stability): no reset/crash/watchdog signature; every
# rerun reaches Overview and reports no [FAIL]; every smoke ends 120/120; the
# free heap shows no downward trend; enough reruns; full duration.

HEAP_SLOPE_LIMIT = -8.0   # bytes per cycle; below this the heap is trending down
HEAP_DROP_LIMIT = 1024    # bytes, last vs first "[MEM] now" free


def evaluate(d, minutes_target, min_reruns):
    host = list(re.finditer(rb"\[host\] sent '(\w+)' at \+([\d.]+)s", d))
    elapsed = float(host[-1][2]) / 60 if host else 0.0
    cut = False
    reruns = rerun_bad = smoke_bad = smoke_end = 0
    # Validate each command independently: totals cannot prove event ordering.
    # Only a final, started smoke without completion evidence may be truncated.
    finalized = b"[stability] END" in d
    for i, h in enumerate(host):
        seg = d[h.end():host[i + 1].start() if i + 1 < len(host) else len(d)]
        if h[1] == b"r":
            summary = re.search(rb"=== Summary:[^\n]*===", seg)
            overview = re.search(rb"overview after \d+ ms hold", seg)
            if summary and overview and summary.end() <= overview.start():
                reruns += 1
            else:
                rerun_bad += 1
        elif h[1] == b"t":
            begins = list(re.finditer(rb"\[SMOKE\] BEGIN rounds=4 steps=120", seg))
            ends = list(re.finditer(rb"\[SMOKE\] END passed=(\d+) expected=(\d+)", seg))
            memory = list(re.finditer(rb"\[MEM\] now", seg))
            smoke_end += len(ends)
            complete = (len(begins) == len(ends) == len(memory) == 1
                        and begins[0].end() <= ends[0].start()
                        and ends[0].end() <= memory[0].start()
                        and ends[0][1] == ends[0][2] == b"120")
            truncated = (i == len(host) - 1 and not finalized
                         and len(begins) == 1 and not ends and not memory
                         and b"[SMOKE] END" not in seg
                         and b"[stability" not in seg)
            if truncated:
                cut = True
            elif not complete:
                smoke_bad += 1
    # Reject orphaned, malformed, or extra smoke records outside command segments.
    total_begins = len(re.findall(rb"\[SMOKE\] BEGIN", d))
    total_ends = len(re.findall(rb"\[SMOKE\] END", d))
    expected_begins = sum(h[1] == b"t" for h in host)
    if total_begins != expected_begins or total_ends != smoke_end:
        smoke_bad += 1
    smoke_bad += len(re.findall(rb"\[SMOKE\] FAIL", d))
    fail_lines = len(re.findall(rb"\[FAIL\]", d))
    rerun_fail_lines = fail_lines
    mem = [tuple(map(int, m)) for m in re.findall(rb"\[MEM\] now\s+free=(\d+) max_alloc=(\d+) min_free=(\d+)", d)]
    slope = 0.0
    if len(mem) >= 2:
        xs = range(len(mem))
        ys = [m[0] for m in mem]
        mx, my = sum(xs) / len(mem), sum(ys) / len(mem)
        den = sum((x - mx) ** 2 for x in xs)
        slope = sum((x - mx) * (y - my) for x, y in zip(xs, ys)) / den if den else 0.0
    drop = (mem[0][0] - mem[-1][0]) if mem else 0
    crash = len(CRASH.search(d) and CRASH.findall(d) or [])
    checks = {
        "no_crash_reset_wdt": crash == 0,
        "reruns_reach_overview": rerun_bad == 0,
        "no_FAIL_lines": rerun_fail_lines == 0,
        "smoke_all_120": smoke_bad == 0 and smoke_end > 0,
        "heap_no_downtrend": len(mem) >= 2 and slope >= HEAP_SLOPE_LIMIT and drop <= HEAP_DROP_LIMIT,
        "enough_reruns": reruns >= min_reruns,
        "full_duration": elapsed >= minutes_target,
    }
    return {
        "elapsed_min": elapsed, "reruns": reruns, "rerun_bad": rerun_bad, "fail_lines": rerun_fail_lines,
        "smoke_end": smoke_end, "smoke_bad": smoke_bad, "cut": cut, "crash": crash, "mem_n": len(mem),
        "free_first": mem[0][0] if mem else 0, "free_last": mem[-1][0] if mem else 0,
        "free_range": (min(m[0] for m in mem), max(m[0] for m in mem)) if mem else (0, 0),
        "max_alloc_range": (min(m[1] for m in mem), max(m[1] for m in mem)) if mem else (0, 0),
        "min_free_lowest": min(m[2] for m in mem) if mem else 0,
        "slope_b_per_cycle": slope, "checks": checks,
    }


def report(r, log_path, append=False):
    c = r["checks"]
    stability_ok = all(v for k, v in c.items() if k != "full_duration")
    verdict = "PASS" if stability_ok and c["full_duration"] else ("PASS-SHORT" if stability_ok else "FAIL")
    line = (f"[stability] END minutes={r['elapsed_min']:.1f} reruns={r['reruns']} rerun_bad={r['rerun_bad']} "
            f"fail_lines={r['fail_lines']} smoke_end={r['smoke_end']} smoke_bad={r['smoke_bad']} cut={r['cut']} "
            f"crash={r['crash']} free={r['free_first']}->{r['free_last']} range={r['free_range']} "
            f"slope={r['slope_b_per_cycle']:+.2f}B/cycle max_alloc={r['max_alloc_range']} "
            f"min_free_lowest={r['min_free_lowest']} checks={ {k: int(v) for k, v in c.items()} } -> {verdict}\n")
    sys.stdout.write(line)
    if append:
        with open(log_path, "ab") as f:
            f.write(line.encode())
    return 0 if verdict == "PASS" else (2 if verdict == "PASS-SHORT" else 1)


if __name__ == "__main__":
    if len(sys.argv) >= 3 and sys.argv[1] == "--analyze":
        # python stability_run.py --analyze LOG [--minutes 60] [--min-reruns 30]
        ap = argparse.ArgumentParser()
        ap.add_argument("--analyze", dest="log", required=True)
        ap.add_argument("--minutes", type=float, default=60.0)
        ap.add_argument("--min-reruns", type=int, default=30)
        a = ap.parse_args()
        sys.exit(report(evaluate(open(a.log, "rb").read(), a.minutes, a.min_reruns), a.log))
    main()
