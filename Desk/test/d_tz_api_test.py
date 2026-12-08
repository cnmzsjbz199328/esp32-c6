#!/usr/bin/env python3
"""Phase D device checks over the LAN API (E2): timezone/DST conversion on the
device's newlib, validator rejection, forced DST transitions, secret leakage.

Run from the repo root with the venv python, by IP (".local" lookups add ~5 s on macOS):
  DESK_HOST=192.168.0.104 python Desk/test/d_tz_api_test.py
Restores the original tz/tz_name and sets the wall clock back to host time.
"""
import datetime as dt
import glob
import json
import os
import sys
import time
from zoneinfo import ZoneInfo

sys.path.insert(0, os.path.dirname(__file__))
import api_test as a  # noqa: E402

ZONES = {  # name shown on the phone page -> POSIX TZ string it sends
    "Australia/Adelaide": "ACST-9:30ACDT,M10.1.0,M4.1.0/3",
    "Australia/Darwin": "ACST-9:30",
    "Pacific/Auckland": "NZST-12NZDT,M9.5.0,M4.1.0/3",
    "Europe/London": "GMT0BST,M3.5.0/1,M10.5.0",
    "America/New_York": "EST5EDT,M3.2.0,M11.1.0",
    "Asia/Kolkata": "IST-5:30",
    "UTC": "UTC0",
}
fails = 0


def check(name, ok, detail=""):
    global fails
    fails += 0 if ok else 1
    print("[%s] %s %s" % ("PASS" if ok else "FAIL", name, detail), flush=True)


def set_tz(name, tz):
    c, j, _ = a.req("POST", "/api/settings", {"tz": tz, "tz_name": name})
    return c


def device_time():
    t = a.status()["time"]
    return t


def expected(zone, unix):
    d = dt.datetime.fromtimestamp(unix, ZoneInfo(zone))
    return d.strftime("%Y-%m-%dT%H:%M:%S%z"), bool(d.dst())


def compare(label, zone, t):
    want, want_dst = expected(zone, t["unix"])
    # status is assembled within one request; allow the seconds to tick once
    got = t["local"]
    near = got[:16] == want[:16] and got[-5:] == want[-5:]
    check(label, near and t["dst"] == want_dst, "device=%s dst=%s expected=%s dst=%s" % (got, t["dst"], want, want_dst))


def set_clock(unix_s):
    c, j, _ = a.req("POST", "/api/time", {"epoch_ms": int(unix_s * 1000)})
    return c


def main():
    orig = a.req("GET", "/api/settings")[1]
    orig = orig.get("settings", orig)
    try:
        t = device_time()
        check("clock valid", t["valid"], "source=%s last_sync=%s" % (t["source"], t["last_sync"]))
        check("device unix within 2 s of host", abs(t["unix"] - time.time()) < 2, "delta=%.2f" % (t["unix"] - time.time()))

        for zone, tz in ZONES.items():
            c = set_tz(zone, tz)
            check("set tz %s" % zone, c == 200, str(c))
            time.sleep(0.3)
            compare("now in %s" % zone, zone, device_time())

        for bad in ("EST5EDT", "UTC", "ABC-5:60", "../etc/passwd"):
            c = set_tz("Bad", bad)
            check("reject tz %r" % bad, c == 400, str(c))
        check("tz unchanged after rejects", device_time()["tz"] == "UTC0")

        # Forced transitions on the device's own newlib rules (Adelaide).
        set_tz("Australia/Adelaide", ZONES["Australia/Adelaide"])
        for label, utc in (("DST end 2027-04-04 03:00 ACDT", dt.datetime(2027, 4, 3, 16, 30, tzinfo=dt.timezone.utc)),
                           ("DST start 2027-10-03 02:00 ACST", dt.datetime(2027, 10, 2, 16, 30, tzinfo=dt.timezone.utc))):
            edge = utc.timestamp()
            for off in (-120, 120):  # wide enough for request latency
                c = set_clock(edge + off)
                if c not in (200, 202):
                    check("set clock for %s" % label, False, str(c))
                    break
                time.sleep(0.2)
                compare("%s %+ds" % (label, off), "Australia/Adelaide", device_time())
    finally:
        set_clock(time.time())
        set_tz(orig.get("tz_name", "UTC"), orig.get("tz", "UTC0"))
        t = device_time()
        delta = t["unix"] - time.time()
        check("restored tz and wall clock", t["tz"] == orig.get("tz") and abs(delta) < 2,
              "tz=%s source=%s delta=%.2f" % (t["tz"], t["source"], delta))

    # D8: secrets must not appear in API responses or saved logs.
    token = a.TOKEN
    st = json.dumps(a.status())
    sett = json.dumps(a.req("GET", "/api/settings")[1])
    check("status/settings carry no token", token not in st and token not in sett)
    check("settings carry no Wi-Fi password field", "pass" not in sett.lower())
    leaked = [p for p in glob.glob("Desk/logs/*") if token in open(p, errors="ignore").read()]
    check("no saved log contains the API token", not leaked, ",".join(leaked))
    print("[d_tz_api] END %s" % ("all checks passed" if not fails else "%d failed" % fails), flush=True)
    sys.exit(1 if fails else 0)


if __name__ == "__main__":
    main()
