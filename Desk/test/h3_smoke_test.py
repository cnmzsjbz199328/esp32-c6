#!/usr/bin/env python3
"""H3 device smoke test over USB serial (E2).

  ~/.venvs/esp32-c6/bin/python Desk/test/h3_smoke_test.py [--port /dev/cu.usbmodemXXXX] [--exit-app] [--tag NAME]

Sends ":smoke" to the DeskOS serial console and waits (<= 30 s) for
"[SMOKE] END passed=N expected=N". The device checks: boot (no safe mode),
appfs mounted with >= 64 KB free, settings readable, both built-in games
installed, one runtime cycle (launch desk.dino, 30 frames, exit, free heap
back within +-1 KB), timer state, Wi-Fi connected, HTTP server, catalog
service, OTA slot state (valid, or undefined after a USB flash), heap floors.
The device refuses the runtime check while an app is open; --exit-app sends
":smoke-exit-app" first (leaves timer alerts open).

The host passes only if: the END line arrived, passed == expected, every
expected check name printed exactly one PASS/FAIL line, and no [BOOT] line
(reset) appeared. Opens the port without resetting the chip (same DTR/RTS
order as SelfTest/tools/serial_capture.py, whose open_port() is reused).
Raw output: Desk/logs/h3_smoke_<tag>_<stamp>.log
"""
import argparse
import os
import re
import sys
import threading
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", ".."))
sys.path.insert(0, os.path.join(ROOT, "SelfTest", "tools"))
import serial_capture as sc  # noqa: E402

EXPECTED = ("boot", "appfs", "settings", "builtins", "runtime", "timer", "wifi", "web", "catalog", "ota", "heap")
END_RE = re.compile(rb"\[SMOKE\] END passed=(\d+) expected=(\d+)\r?\n")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--port", default=None)
    ap.add_argument("--exit-app", action="store_true")
    ap.add_argument("--tag", default="run")
    ap.add_argument("--timeout", type=float, default=30.0)
    args = ap.parse_args()
    port = args.port or "/dev/" + sorted(p for p in os.listdir("/dev") if p.startswith("cu.usbmodem"))[0]
    sc.hard_deadline(args.timeout + 20)
    stamp = time.strftime("%Y%m%d_%H%M%S")
    log_path = os.path.join(ROOT, "Desk", "logs", "h3_smoke_%s_%s.log" % (args.tag, stamp))

    s = sc.open_port(port, time.time() + 5)
    if s is None:
        print("[h3] FAIL cannot open %s" % port)
        sys.exit(2)
    buf = b""
    try:
        time.sleep(0.3)
        s.reset_input_buffer()
        if args.exit_app:
            s.write(b"\n:smoke-exit-app\n")
            time.sleep(1.5)
        s.write(b"\n:smoke\n")
        deadline = time.time() + args.timeout
        while time.time() < deadline:
            b = s.read(4096)
            if b:
                buf += b
                if END_RE.search(buf):
                    time.sleep(0.2)
                    buf += s.read(4096)
                    break
    except (OSError, sc.serial.SerialException) as e:
        buf += b"\n[host] serial error: %s\n" % str(e).encode()
    # Save before closing: on this Mac the first close() after a chip reset has
    # blocked for 30-400 s (2026-12-07), which no signal handler can interrupt.
    with open(log_path, "wb") as f:
        f.write(b"[host] sent ':smoke' to %s at %s\n" % (port.encode(), stamp.encode()))
        f.write(buf)

    text = buf.decode("utf-8", "replace")
    results = []

    def check(name, ok, detail=""):
        results.append(bool(ok))
        print("[%s] %s %s" % ("PASS" if ok else "FAIL", name, detail))

    for line in text.splitlines():
        if line.startswith("[SMOKE]"):
            print("  " + line)
    m = END_RE.search(buf)
    check("END line received within %.0f s" % args.timeout, m is not None)
    lines = re.findall(r"^\[SMOKE\] (PASS|FAIL) (\S+)", text, re.M)
    names = [n for _, n in lines]
    if m:
        passed, expected = int(m.group(1)), int(m.group(2))
        check("device: passed == expected", passed == expected, "passed=%d expected=%d" % (passed, expected))
        check("device line count matches END", len(lines) == expected and sum(r == "PASS" for r, _ in lines) == passed,
              "%d lines, %d PASS" % (len(lines), sum(r == "PASS" for r, _ in lines)))
    missing = [n for n in EXPECTED if names.count(n) != 1]
    check("every expected check printed once (%d)" % len(EXPECTED), not missing, "missing/duplicated: %s" % missing)
    check("no reset during the smoke run", "[BOOT]" not in text and "Guru Meditation" not in text)
    print("log: " + os.path.relpath(log_path, ROOT))
    print("[h3] END passed=%d expected=%d" % (sum(results), len(results)), flush=True)
    closer = threading.Thread(target=sc.close_quietly, args=(s,), daemon=True)
    closer.start()
    closer.join(5.0)
    if closer.is_alive():
        print("[h3] note: closing the serial port blocked > 5 s (host USB driver); results above are final",
              flush=True)
    sys.stdout.flush()
    os._exit(0 if all(results) else 1)


if __name__ == "__main__":
    main()
