#!/usr/bin/env python3
"""Time-bounded timer checks against the device; optional 600-second drift run."""
import argparse
import json
import os
import subprocess
import sys
import time
import api_test as a


def wait(pred, seconds=10):
    end = time.monotonic() + seconds
    while time.monotonic() < end:
        try:
            s = a.status()
            if pred(s):
                return s
        except OSError:
            pass
        time.sleep(0.1)
    raise AssertionError("device state deadline expired")


def command(action):
    code, _, _ = a.req("POST", "/api/timer?action=" + action)
    assert code == 202, code
    time.sleep(0.15)


def check(name, value, detail=""):
    print("[%s] %s %s" % ("PASS" if value else "FAIL", name, detail), flush=True)
    assert value, name


def main():
    p = argparse.ArgumentParser()
    p.add_argument("--drift", action="store_true")
    args = p.parse_args()
    original = a.req("GET", "/api/settings")[1]
    print("settings keys", list(original), flush=True)
    settings = original.get("settings", original)
    try:
        check("timer requires auth", a.req("POST", "/api/timer?action=start", token=False)[0] == 401)
        check("unknown action rejected", a.req("POST", "/api/timer?action=bogus")[0] == 400)
        a.req("POST", "/api/settings", {"countdown_s": 5})
        command("countdown")
        a.install(a.build("echo"))
        a.req("POST", "/api/apps/launch?id=test.echo")
        wait(lambda s: s["app"]["state"] == "running")
        command("start")
        s = wait(lambda s: s.get("screen") == "timer_alarm", 9)
        check("alarm pauses foreground app", s["app"]["state"] == "paused", json.dumps(s["timer"]))
        command("ack")
        s = wait(lambda s: s.get("screen") == "app" and s["app"]["state"] == "running")
        check("dismiss resumes foreground app", True)
        a.key("b", "l")
        wait(lambda s: not s["app"]["id"])
        a.req("POST", "/api/settings", {"countdown_s": 30})
        command("countdown"); command("start")
        time.sleep(1)
        command("pause")
        s = wait(lambda s: s["timer"]["state"] == "paused")
        left = s["timer"]["remaining_ms"]
        time.sleep(1.2)
        check("paused time remains fixed", a.status()["timer"]["remaining_ms"] == left)
        command("resume")
        before = a.status()["timer"]["remaining_ms"]
        a.req("POST", "/api/reboot")
        time.sleep(2)
        s = wait(lambda s: s["uptime_s"] < 20 and s["timer"]["state"] == "running", 20)
        check("RTC soft-reset continuity", 0 < s["timer"]["remaining_ms"] < before,
              "before=%d after=%d" % (before, s["timer"]["remaining_ms"]))
        command("cancel")
        if args.drift:
            a.req("POST", "/api/settings", {"countdown_s": 600})
            command("countdown")
            t0 = time.monotonic()
            a.req("POST", "/api/timer?action=start")
            t1 = time.monotonic()
            print("[DRIFT] start host interval", t0, t1, flush=True)
            s = wait(lambda s: s["timer"]["state"] == "alarm", 604)
            t2 = time.monotonic()
            # Status is published once per second: it cannot locate the deadline
            # to <=1s reliably. Serial due/start timestamps are retained alongside
            # host brackets; do not turn polling delay into claimed timer drift.
            print("[DRIFT] alarm host observed", t2, "elapsed bracket", t2-t1, t2-t0,
                  "status", json.dumps(s["timer"]), flush=True)
            check("600-second countdown reached alarm", 599 <= t2-t1 <= 603)
            print("[DRIFT] <=1s acceptance requires serial deadline/host alignment; polling alone is insufficient", flush=True)
            command("ack")
        print("[timer_api] END all requested checks passed", flush=True)
    finally:
        command("cancel")
        a.req("POST", "/api/settings", {k: settings[k] for k in ("countdown_s",)})
        a.uninstall("test.echo", keep=False)


if __name__ == "__main__":
    main()
