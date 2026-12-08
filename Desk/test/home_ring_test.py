#!/usr/bin/env python3
"""Home ring launcher regression (E2): keys over serial, screen name over HTTP, LED via `:led`.

Checks that every entry opens the same screen as before the ring layout
(CLOCK clock, TIMER timer, GAMES/APPS applist, STORE store, SETTINGS settings),
that B hold returns home, B click steps forward and A hold steps back, that the
"[UI] launcher -> NAME" serial line still appears (f_store_test.py relies on it),
and that the system LED marker follows the focus: entries 0..5 light UI slots
0,1,3,4,5,7 (`kLedForItem` in ui/screens.cpp). Needs the L1 `:led` command.

    DESK_HOST=192.168.0.104 ~/.venvs/esp32-c6/bin/python Desk/test/home_ring_test.py [--port PORT]

Starts from whatever the home focus is: it steps B until the marker is on slot 0.
No app may be open. Opens the port without resetting the chip.
"""
import argparse
import json
import os
import re
import sys
import time
import urllib.request

import serial

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
HOST = os.environ.get("DESK_HOST", "c6desk.local")
TOKEN = open(os.path.join(ROOT, "build", "desk_token")).read().strip()
ENTRIES = [("CLOCK", "clock"), ("TIMER", "timer"), ("GAMES", "applist"),
           ("APPS", "applist"), ("STORE", "store"), ("SETTINGS", "settings")]
LED_FOR_ENTRY = [0, 1, 3, 4, 5, 7]
results = []


def check(name, ok, detail=""):
    results.append(bool(ok))
    print("[%s] %s %s" % ("PASS" if ok else "FAIL", name, detail), flush=True)


def screen():
    r = urllib.request.Request("http://%s/api/status" % HOST, headers={"X-Desk-Token": TOKEN})
    with urllib.request.urlopen(r, timeout=8) as resp:
        return json.loads(resp.read())["screen"]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--port", default=None)
    args = ap.parse_args()
    port = args.port or "/dev/" + sorted(p for p in os.listdir("/dev") if p.startswith("cu.usbmodem"))[0]
    log_path = os.path.join(ROOT, "Desk", "logs", "home_ring_test_%s.log" % time.strftime("%Y%m%d_%H%M%S"))
    s = serial.Serial()
    s.port, s.baudrate, s.timeout = port, 115200, 0.05
    s.dtr, s.rts = True, False  # same no-reset open as SelfTest/tools/serial_capture.py
    s.open()
    s.dtr = False
    log = open(log_path, "wb")

    def send(data, wait):
        s.write(data.encode())
        buf = b""
        end = time.time() + wait
        while time.time() < end:
            buf += s.read(4096)
        log.write(buf)
        return buf

    def lit():
        m = re.search(rb"\[LED\] top=(\w+) fx=(\w+) out=([0-9A-F ]+)", send(":led\n", 0.4))
        if not m:
            return None
        on = [i for i, v in enumerate(m.group(3).split()) if v != b"000000"]
        return m.group(1).decode(), m.group(2).decode(), on

    try:
        check("starts on the launcher", screen() == "launcher", screen())
        for _ in range(6):  # bring the focus to CLOCK (marker on slot 0)
            r = lit()
            if r and r[2] == [0]:
                break
            send("b", 0.5)
        for i, (label, want) in enumerate(ENTRIES):
            if i:
                out = send("b", 0.6)
                check("B click -> %s" % label, ("launcher -> %s" % label).encode() in out)
            r = lit()
            check("LED marker for %s" % label, r == ("system", "marker", [LED_FOR_ENTRY[i]]),
                  "%s (want slot %d)" % (r, LED_FOR_ENTRY[i]))
            send("a", 1.0)
            got = screen()
            check("A opens %s" % label, got == want, got)
            send("B", 1.8)
            got = screen()
            check("B hold back from %s" % label, got == "launcher", got)
        check("B click wraps to CLOCK", b"launcher -> CLOCK" in send("b", 0.6))
        check("A hold steps back to SETTINGS", b"launcher -> SETTINGS" in send("A", 1.8))
        r = lit()
        check("LED marker follows A hold", r == ("system", "marker", [7]), str(r))
        check("B click returns to CLOCK", b"launcher -> CLOCK" in send("b", 0.6))
    finally:
        s.close()
        log.close()
    print("[HOME] END passed=%d expected=%d  log: %s" % (sum(results), len(results), os.path.relpath(log_path, ROOT)))
    return 0 if all(results) else 1


if __name__ == "__main__":
    sys.exit(main())
