#!/usr/bin/env python3
"""Phase D3 device checks over the LAN API (E2, computer instead of phone):
brightness / idle-dim / timer settings apply, survive a soft restart, reject
out-of-range values; original values are restored afterwards.

  DESK_HOST=192.168.0.104 python Desk/test/d_settings_api_test.py
"""
import os
import sys
import time

sys.path.insert(0, os.path.dirname(__file__))
import api_test as a  # noqa: E402

fails = 0
NEW = {"brightness": 55, "dim_after_s": 45, "dim_level": 12, "focus_min": 30, "short_min": 4, "countdown_s": 420,
       "clock_24h": False}


def check(name, ok, detail=""):
    global fails
    fails += 0 if ok else 1
    print("[%s] %s %s" % ("PASS" if ok else "FAIL", name, detail), flush=True)


def settings():
    j = a.req("GET", "/api/settings")[1]
    return j.get("settings", j)


def wait_up(seconds=40):
    end = time.time() + seconds
    while time.time() < end:
        try:
            c, j, _ = a.req("GET", "/api/status", timeout=3)
            if c == 200:
                return j
        except OSError:
            pass
        time.sleep(1)
    return None


def main():
    orig = settings()
    try:
        c = a.req("POST", "/api/settings", NEW)[0]
        check("apply brightness/dim/timer settings", c == 200, str(c))
        s = settings()
        check("values read back", all(s.get(k) == v for k, v in NEW.items()), str({k: s.get(k) for k in NEW}))
        for field, bad in (("brightness", 4), ("brightness", 101), ("dim_level", 101), ("focus_min", 0),
                           ("countdown_s", 4)):
            c = a.req("POST", "/api/settings", {field: bad})[0]
            check("reject %s=%s" % (field, bad), c == 400, str(c))
        check("rejects left values unchanged", all(settings().get(k) == v for k, v in NEW.items()))
        up0 = a.status()["uptime_s"]
        a.req("POST", "/api/reboot")
        time.sleep(3)
        st = wait_up()
        check("device back after soft restart", st is not None and st["uptime_s"] < up0, str(st and st["uptime_s"]))
        s = settings()
        check("settings persisted across restart", all(s.get(k) == v for k, v in NEW.items()),
              str({k: s.get(k) for k in NEW}))
    finally:
        c = a.req("POST", "/api/settings", {k: orig[k] for k in NEW})[0]
        check("original settings restored", c == 200 and all(settings().get(k) == orig[k] for k in NEW))
    print("[d_settings_api] END %s" % ("all checks passed" if not fails else "%d failed" % fails), flush=True)
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
