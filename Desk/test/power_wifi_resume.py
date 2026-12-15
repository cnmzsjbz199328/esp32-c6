#!/usr/bin/env python3
"""Time from a C6 light-sleep wake until the web API answers 'online' again.

  power_wifi_resume.py --port /dev/cu.usbmodemX --host 192.168.0.N OUTDIR [N]

Serial starts a forced 2 s sleep (':power-test sleep 2'); the flushed
'[POWER] light sleep' line marks the sleep start, so the timer wake is
2.0 s later. /api/info is polled every 0.2 s from the command on; the
result is the first online answer after the wake, minus the wake time.
The resume log line itself is printed while the host link is stalled,
so it cannot be used. Only this process owns the serial port.
"""
import argparse
import json
from pathlib import Path
import time
import urllib.request

import serial


def online(host):
    try:
        with urllib.request.urlopen(f"http://{host}/api/info", timeout=0.5) as r:
            return json.loads(r.read().decode()).get("online") is True
    except Exception:
        return False


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--port", required=True)
    ap.add_argument("--host", required=True)
    ap.add_argument("outdir", type=Path)
    ap.add_argument("n", type=int, nargs="?", default=3)
    a = ap.parse_args()
    a.outdir.mkdir(parents=True, exist_ok=False)
    runs = []
    log = (a.outdir / "events.log").open("x")

    def note(text):
        log.write(f"{time.time():.3f} {text}\n")
        log.flush()

    for i in range(a.n):
        s = serial.Serial()
        s.port, s.baudrate, s.timeout = a.port, 115200, 0
        s.dtr, s.rts, s.exclusive = True, False, True  # no reset on open
        s.open()
        s.dtr = False
        time.sleep(1.0)
        s.read(65536)
        if not online(a.host):
            note(f"run {i}: not online before the sleep; stopped")
            s.close()
            break
        s.write(b":power-test sleep 2\n")
        t_cmd = time.monotonic()
        note(f"run {i}: sleep command")
        buf, t_sleep = b"", None
        while time.monotonic() - t_cmd < 15 and t_sleep is None:
            try:
                buf += s.read(4096)
            except Exception as e:
                note(f"run {i}: port lost {e!r}")
                break
            if b"[POWER] light sleep;" in buf:
                t_sleep = time.monotonic()
            time.sleep(0.005)
        try:
            s.close()
        except Exception:
            pass
        if t_sleep is None:
            note(f"run {i}: sleep line not seen; stopped")
            runs.append(dict(run=i, result="sleep line not seen"))
            break
        t_wake = t_sleep + 2.0
        went_down, t_online = False, None
        while time.monotonic() - t_wake < 30:
            ok = online(a.host)
            now = time.monotonic()
            if not ok:
                went_down = True
            elif now > t_wake and went_down:
                t_online = now
                break
            time.sleep(0.2)
        r = dict(run=i, wifi_went_down=went_down,
                 wake_to_online_s=round(t_online - t_wake, 2) if t_online else None)
        note(f"run {i}: {json.dumps(r)}")
        runs.append(r)
        time.sleep(3)
    (a.outdir / "results.json").write_text(json.dumps(runs, indent=1) + "\n")
    for r in runs:
        print(json.dumps(r))


if __name__ == "__main__":
    main()
