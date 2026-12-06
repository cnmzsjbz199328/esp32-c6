#!/usr/bin/env python3
"""E3 stability run for SelfTest: long, unattended, over serial only.

Each cycle: card actions (SD retry, Wi-Fi rescan, LED chase, backlight 50 %),
back to Overview, a full rerun of all tests, then the 120-step smoke test.
Watches for resets (ROM banner "ESP-ROM" / "rst:"), crashes ("Guru
Meditation", "abort()", "panic"), smoke failures, and the heap trend from
"[MEM] now" lines. Never resets the chip itself; bounded by --minutes plus a
hard deadline.

    python SelfTest/tools/stability_run.py <PORT> SelfTest/logs/e3_stability_<ts>.log --minutes 60
Exit code 0 = no reset/crash/smoke failure and at least --min-reruns reruns.
"""
import argparse
import os
import re
import signal
import sys
import time

import serial

CRASH = re.compile(rb"ESP-ROM|rst:0x|Guru Meditation|abort\(\)|panic|Backtrace")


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
    crash = bool(CRASH.search(buf))
    s.reset_output_buffer()
    s.close()
    minutes = (time.time() - t0) / 60
    first, last = (mem[0], mem[-1]) if mem else ((0, 0, 0), (0, 0, 0))
    free_min = min(x[0] for x in mem) if mem else 0
    ok = not crash and smoke_bad == 0 and reruns >= a.min_reruns and minutes >= a.minutes * 0.98
    note(f"END minutes={minutes:.1f} cycles={cycles} reruns={reruns} smoke_ok={smoke_ok} smoke_bad={smoke_bad} "
         f"crash_or_reset={crash} mem_first={first} mem_last={last} free_lowest={free_min} -> {'PASS' if ok else 'FAIL'}")
    log.close()
    sys.exit(0 if ok else 1)


if __name__ == "__main__":
    main()
