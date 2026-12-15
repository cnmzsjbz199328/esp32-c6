#!/usr/bin/env python3
"""C6 power check with a USB host attached (E2). Usage: power_usb_test.py --port P OUTDIR

1. Boot timeline after a USB/JTAG reset; a USB host keeps the lit screen on.
2. Normal idle policy (':power-test idle-sleep', no timer wake; the accelerated
   test opts out of the keep-on until the next key): with a USB host the board
   must stop at screen-off, keep answering serial, and accept esptool.
3. Forced diagnostic light sleep (':power-test sleep 25', timer wake): after the
   timer wake the status shows the sleep, and the wake lit the screen before
   Wi-Fi resumed. With --esptool-in-sleep, esptool also runs while the board is
   asleep and reproduces the old failure mechanism. Opening the port then can
   make macOS reset it; the board cannot answer while asleep, and after about
   8 s of failed retries macOS disables the port until a replug (seen
   2026-12-15 22:57), so this is off by default.
   Before the first sleep the LCD reset/chip-select pads are set to be isolated
   in sleep (the black-picture mechanism); after it every listed output is kept
   driven (sleep_isolated=0x00, fix 82c8915).
4. ':smoke' afterwards.

The timer wake is not a key press: physical PLUS/BOOT wake latency is a
hardware observation. Every check is recorded; OUTDIR must be new.
"""
import argparse
import json
import os
import re
import subprocess
import sys
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent / "tools"))
import coop_peer as peer  # noqa: E402

PY = str(Path.home() / ".venvs/esp32-c6/bin/python")


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--port", required=True)
    ap.add_argument("outdir", type=Path)
    ap.add_argument("--esptool-in-sleep", action="store_true",
                    help="run esptool during the forced sleep (may leave the port disabled until a replug)")
    a = ap.parse_args()
    a.outdir.mkdir(parents=True, exist_ok=False)
    results, timings = [], {}

    def check(name, ok, detail=""):
        results.append(dict(name=name, ok=bool(ok), detail=str(detail)[:400]))
        print(f"[{'PASS' if ok else 'FAIL'}] {name} {detail}", flush=True)

    d = peer.Dev(a.port, str(a.outdir))

    def cmd(text, wait=0.4):
        n = len(d.lines)
        d.send(text + "\n", wait)
        return d.lines[n:]

    def power():
        lines = cmd(":power-status", 0.4)
        pw = " ".join(x for x in lines if x.startswith("[POWER] status"))
        return dict(re.findall(r"(\w+)=(-?\w+)", pw)), " ".join(lines)

    def esptool(tag, extra):
        r = subprocess.run([PY, "-m", "esptool", "--chip", "esp32c6", "--port", a.port] + extra + ["chip-id"],
                           capture_output=True, text=True)
        (a.outdir / f"esptool-{tag}.txt").write_text(r.stdout + r.stderr + f"\n[exit {r.returncode}]\n")
        return r.returncode, r.stdout + r.stderr

    try:
        # 1. Boot timeline.
        d.pump(0.3)
        n = len(d.lines)
        d.s.rts = True
        time.sleep(0.1)
        d.s.rts = False
        line = d.wait_line(r"\[BOOT\] reset=\d+ rtc_since_power_valid", 12, n)
        check("boot timeline printed", line, line)
        m = line and re.search(r"first LED \+(\d+) ms, first screen \+(\d+) ms, launcher \+(\d+) ms", line)
        if m:
            led, lcd, ready = map(int, m.groups())
            timings["boot_after_setup_ms"] = dict(led=led, screen=lcd, launcher=ready)
            check("first LED <= 200 ms after setup", led <= 200, led)
        check("Wi-Fi reconnects", d.wait_line(r"\[NET\] connected", 20, n), "")
        out = " ".join(cmd(":smoke", 4.0))
        tm = re.search(r"timer state=(\w+)", out)
        timings["timer_state"] = tm.group(1) if tm else None
        check("timer idle (a running timer would also block sleep)", tm and tm.group(1) in ("idle", "paused"),
              tm.group(0) if tm else out[-200:])
        st, raw = power()
        check("awake, USB host seen", st.get("stage") == "0" and st.get("usb_host") == "1", raw)
        check("USB host keeps the lit screen on", st.get("usb_keep_lit") == "1"
              and d.wait_line(r"USB host attached: a lit screen stays on", 1, n), raw)

        # 2. Normal policy with a USB host: screen off only, serial and esptool work.
        n = len(d.lines)
        cmd(":power-test idle-sleep", 0.5)
        check("idle test opts out of the USB keep-on",
              d.wait_line(r"USB keep-on off", 2, n), "")
        check("sleep held off for the USB host",
              d.wait_line(r"light sleep held off: USB host attached", 3, n), "")
        d.pump(15)
        check("no light sleep in 15 s", not any("[POWER] light sleep;" in x for x in d.lines[n:]))
        st, raw = power()
        check("screen-off stage, serial answers", st.get("stage") == "2" and st.get("off") == "1"
              and st.get("sleeps") == "0", raw)
        d.s.close()
        rc, out = esptool("idle-usb", [])
        check("esptool connects while idle at screen-off", rc == 0 and "Connected to ESP32-C6" in out, f"exit {rc}")
        time.sleep(3)
        d = peer.Dev(a.port, str(a.outdir))
        d.pump(1.0)
        st, raw = power()
        check("fresh boot after esptool (no sleep since)", "[BOOT] reset=" in raw and st.get("sleeps") == "0", raw)
        iso = st.get("sleep_isolated")
        timings["sleep_isolated_before_first_sleep"] = iso
        # Mechanism, not a pass condition of the fix: the SDK isolates the LCD
        # reset (bit 0) and chip select (bit 1) pads in sleep unless told not to.
        check("before any sleep: LCD RST/CS pads set to float in sleep", iso and int(iso, 16) & 0x03 == 0x03, iso)
        d.wait_line(r"\[NET\] connected", 20, 0)

        # 3. Forced diagnostic sleep: the old mechanism, reproduced on purpose.
        n = len(d.lines)
        cmd(":power-test sleep 25", 0.5)
        slept = d.wait_line(r"\[POWER\] light sleep;", 14, n)
        t_sleep = time.monotonic()
        check("forced light sleep entered", slept, slept)
        d.s.close()
        if a.esptool_in_sleep:
            rc, out = esptool("forced-sleep", ["--connect-attempts", "2"])
            timings["esptool_during_sleep_exit"] = rc
            check("esptool cannot connect during light sleep (old failure mechanism)",
                  rc != 0 and "No serial data received" in out, f"exit {rc}")
        wait = 25 + 4 - (time.monotonic() - t_sleep)
        if wait > 0:
            time.sleep(wait)
        for _ in range(30):
            if os.path.exists(a.port):
                break
            time.sleep(0.5)
        if not os.path.exists(a.port):
            check("USB port back after the wake", False,
                  "port gone: macOS gave up enumerating while the board slept; replug needed")
            return
        d = peer.Dev(a.port, str(a.outdir))
        d.pump(1.0)
        st, raw = power()
        check("timer wake recorded after the sleep", st.get("sleeps") == "1" and st.get("cause") == "4"
              and st.get("result") == "0", raw)
        lit = int(st.get("last_wake_lit_ms", "-1"))
        timings["timer_wake_screen_lit_ms"] = lit
        # Only meaningful after a real sleep (0 = never woke from one).
        check("screen lit within 200 ms of the wake", st.get("sleeps") == "1" and 0 < lit <= 200, lit)
        iso = st.get("sleep_isolated")
        timings["sleep_isolated_after_sleep"] = iso
        check("LCD, SD, backlight and LED outputs were kept driven through the sleep", iso == "0x00", iso)
        # The resume log is printed while no host port is open and may be lost;
        # last_wake_lit_ms > 0 is recorded only by the new order (screen, then Wi-Fi).
        resumed = [x for x in d.lines if "[POWER] resumed" in x]
        timings["resumed_line"] = resumed[-1] if resumed else "not captured (no host port open at the wake)"
        # The [NET] connected line can be printed before the port is reopened: ask.
        net = ""
        for _ in range(10):
            net = " ".join(x for x in cmd(":net", 0.5) if x.startswith("[NET] state"))
            if "state connected" in net:
                break
            time.sleep(1.5)
        check("Wi-Fi back after the sleep", "state connected" in net, net)

        # 4. Smoke.
        out = " ".join(cmd(":smoke", 4.0))
        sm = re.search(r"\[SMOKE\] END passed=(\d+) expected=(\d+)", out)
        check("smoke all pass", sm and sm.group(1) == sm.group(2), sm.group(0) if sm else out[-300:])
        cmd(":home", 0.3)
        st, raw = power()
        check("final: awake, no forced test pending", st.get("stage") == "0" and st.get("off") == "0", raw)
    finally:
        passed = sum(r["ok"] for r in results)
        (a.outdir / "results.json").write_text(json.dumps(dict(passed=passed, total=len(results), timings=timings,
                                                               results=results), indent=1))
        print(f"RESULT {passed}/{len(results)} timings={timings}")
        try:
            d.s.close()
        except Exception:
            pass


if __name__ == "__main__":
    main()
