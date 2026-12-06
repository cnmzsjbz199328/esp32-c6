#!/usr/bin/env python3
"""B4 boot-guard test on the device (E2). Uses the serial console to force real
crashes (`:panic` = abort()) while an app is in the foreground, and the HTTP API
to observe the result. Writes all serial output to LOG.

    DESK_HOST=192.168.0.104 python Desk/tools/crash_test.py LOG

Checks:
  1. panic while test.echo runs -> reboot reason "panic", crashed_app == test.echo,
     the device shows the RECOVERED notice and does NOT reopen the app, crash count 1
  2. two more crashes -> crash count 3 -> launching it asks for confirmation
  3. three abnormal resets within 30 s of boot -> SAFE MODE (Wi-Fi/HTTP off)
  4. a normal reset leaves safe mode; reinstalling clears the crash count
"""
import json
import os
import re
import sys
import time
import urllib.request

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import devtool  # noqa: E402
import mapk  # noqa: E402

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
HOST = os.environ.get("DESK_HOST", "c6desk.local")
TOKEN = open(os.path.join(ROOT, "build", "desk_token")).read().strip()
ECHO = os.path.join(ROOT, "Desk", "test", "fixtures", "apps", "echo")
RESULTS = []
LOG = None


def api(method, path, data=None, timeout=10):
    r = urllib.request.Request("http://%s%s" % (HOST, path), data=data, method=method,
                               headers={"X-Desk-Token": TOKEN, "Content-Type": "application/octet-stream"})
    try:
        with urllib.request.urlopen(r, timeout=timeout) as resp:
            return json.loads(resp.read() or b"{}")
    except Exception as e:  # noqa: BLE001
        return {"_error": str(e)}


def check(name, cond, detail=""):
    RESULTS.append((name, bool(cond)))
    line = "[%s] %s %s" % ("PASS" if cond else "FAIL", name, detail)
    print(line)
    LOG.write(("\n[host] " + line + "\n").encode())


def serial(send=None, seconds=3.0, until=None):
    s = devtool.open_port(devtool.default_port())
    out = b""
    try:
        if send:
            LOG.write(("\n[host] sent %r\n" % send).encode())
            s.write(send)
        end = time.time() + seconds
        while time.time() < end:
            d = s.read(1024)
            if d:
                out += d
                if until and re.search(until, out):
                    end = min(end, time.time() + 0.3)
    finally:
        s.close()
    LOG.write(out)
    return out.decode("utf-8", "replace")


def reset_rts():
    s = devtool.open_port(devtool.default_port())
    s.rts = True
    time.sleep(0.1)
    s.rts = False
    s.close()


def wait_http(seconds=25):
    end = time.time() + seconds
    while time.time() < end:
        st = api("GET", "/api/status", timeout=3)
        if "uptime_s" in st:
            return st
        time.sleep(1)
    return {}


def crash_with_app(app_id):
    api("POST", "/api/apps/launch?id=" + app_id)
    time.sleep(2)
    st = api("GET", "/api/status")
    if st.get("app", {}).get("id") != app_id:
        return None, ""
    out = serial(b":panic\n", seconds=12, until=rb"\[BOOT\] ready")
    return st, out


def main():
    global LOG
    LOG = open(sys.argv[1], "wb")
    api("POST", "/api/apps/uninstall?id=test.echo&keep_data=0")
    r = api("POST", "/api/apps/install", mapk.build(ECHO))
    check("install echo", r.get("ok"), r.get("message", ""))

    # 1. one crash
    _, out = crash_with_app("test.echo")
    check("serial shows forced abort", "forced abort()" in out)
    check("reboot reason is panic", "reset: panic, foreground app was test.echo" in out,
          (re.findall(r"\[BOOT\] C6 Desk.*", out) or [""])[0])
    st = wait_http()
    check("after reboot: no app running", st.get("app", {}).get("id") == "", str(st.get("app", {}).get("id")))
    check("after reboot: RECOVERED notice on screen", st.get("screen") == "notice", st.get("screen", ""))
    check("boot info names the app", st.get("boot", {}).get("crashed_app") == "test.echo")
    apps = api("GET", "/api/apps").get("apps", [])
    c = [a["crashes"] for a in apps if a["id"] == "test.echo"]
    check("crash count 1", c == [1], str(c))

    # healthy mark comes after 30 s of uptime; wait so the next crashes do not count as a streak
    time.sleep(32)
    for n in (2, 3):
        crash_with_app("test.echo")
        wait_http()
        time.sleep(32)
    apps = api("GET", "/api/apps").get("apps", [])
    c = [a["crashes"] for a in apps if a["id"] == "test.echo"]
    check("crash count 3 after three crashes", c == [3], str(c))
    api("POST", "/api/key?k=b&g=c")  # dismiss the notice
    time.sleep(0.5)
    api("POST", "/api/apps/launch?id=test.echo")
    time.sleep(1.5)
    st = api("GET", "/api/status")
    check("3 crashes: launching asks for confirmation", st.get("screen") == "confirm" and st["app"]["id"] == "",
          st.get("screen", ""))
    api("POST", "/api/key?k=b&g=c")  # say no

    # 3. safe mode: three abnormal resets, each within 30 s of boot
    st = api("GET", "/api/status")
    out = ""
    for i in range(3):
        out = serial(b":panic\n", seconds=12, until=rb"\[BOOT\] ready")
    check("third quick abnormal reset enters SAFE MODE", "SAFE MODE" in out, (re.findall(r"\[BOOT\] C6 Desk.*", out) or [""])[-1])
    check("safe mode: HTTP is off", "uptime_s" not in api("GET", "/api/status", timeout=3))

    # 4. normal reset leaves safe mode
    reset_rts()
    st = wait_http(30)
    check("normal reset leaves safe mode", st and not st.get("boot", {}).get("safe_mode"), str(st.get("boot")))
    r = api("POST", "/api/apps/install", mapk.build(ECHO))
    apps = api("GET", "/api/apps").get("apps", [])
    c = [a["crashes"] for a in apps if a["id"] == "test.echo"]
    check("reinstall clears the crash count", c == [0], str(c))
    api("POST", "/api/apps/uninstall?id=test.echo&keep_data=0")
    failed = [n for n, ok in RESULTS if not ok]
    print("[crash_test] END passed=%d expected=%d" % (len(RESULTS) - len(failed), len(RESULTS)))
    LOG.close()
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
