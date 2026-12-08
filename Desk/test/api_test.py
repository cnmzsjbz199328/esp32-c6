#!/usr/bin/env python3
"""Web/API integration test against a real DeskOS device (E2).

    DESK_HOST=192.168.0.104 ~/.venvs/esp32-c6/bin/python Desk/test/api_test.py [--only NAME,...]

Needs a token registered with `Desk/tools/devtool.py token` (build/desk_token).
Every check confirms afterwards that the device did not restart (uptime keeps
growing, last reset reason unchanged). Run a listen-only serial capture next
to it to keep the device-side evidence ([RT], [STORE], [PERF] lines).
"""
import argparse
import hashlib
import json
import os
import socket
import sys
import time
import urllib.error
import urllib.request

HERE = os.path.dirname(os.path.abspath(__file__))
DESK = os.path.dirname(HERE)
ROOT = os.path.dirname(DESK)
sys.path.insert(0, os.path.join(DESK, "tools"))
import mapk  # noqa: E402

HOST = os.environ.get("DESK_HOST", "c6desk.local")
TOKEN = open(os.path.join(ROOT, "build", "desk_token")).read().strip()
FIX = os.path.join(HERE, "fixtures", "apps")
RESULTS = []


def req(method, path, body=None, token=True, timeout=30, headers=None):
    h = {"X-Desk-Token": TOKEN} if token else {}
    if body is not None and not isinstance(body, (bytes, bytearray)):
        body = json.dumps(body).encode()
        h["Content-Type"] = "application/json"
    elif body is not None:
        h["Content-Type"] = "application/octet-stream"
    h.update(headers or {})
    r = urllib.request.Request("http://%s%s" % (HOST, path), data=body, method=method, headers=h)
    t0 = time.time()
    try:
        with urllib.request.urlopen(r, timeout=timeout) as resp:
            data = resp.read()
            code = resp.status
    except urllib.error.HTTPError as e:
        data, code = e.read(), e.code
    ms = (time.time() - t0) * 1000
    try:
        return code, json.loads(data or b"{}"), ms
    except ValueError:
        return code, {"_raw": data[:200]}, ms


def status():
    return req("GET", "/api/status")[1]


def check(name, cond, detail=""):
    RESULTS.append((name, bool(cond), detail))
    print("[%s] %s %s" % ("PASS" if cond else "FAIL", name, detail))
    return cond


def build(app):
    return mapk.build(os.path.join(FIX, app) if os.path.isdir(os.path.join(FIX, app)) else app)


def install(data):
    return req("POST", "/api/apps/install", data, timeout=60)


def wait_state(app_id, states, seconds=6):
    end = time.time() + seconds
    s = {}
    while time.time() < end:
        s = status()
        if s["app"]["id"] == app_id and s["app"]["state"] in states:
            return s
        if not app_id and s["app"]["id"] == "":
            return s
        time.sleep(0.25)
    return s


def key(k, g):
    req("POST", "/api/key?k=%s&g=%s" % (k, g))


def errors(app_id):
    return req("GET", "/api/apps/errors?id=" + app_id)[1].get("errors", "")


def uninstall(app_id, keep=False):
    return req("POST", "/api/apps/uninstall?id=%s&keep_data=%d" % (app_id, 1 if keep else 0))


# ---------------------------------------------------------------- tests

def t_auth():
    c, j, _ = req("GET", "/api/status", token=False)
    check("auth: no token -> 401", c == 401, str(c))
    c, j, _ = req("GET", "/api/status", headers={"X-Desk-Token": "0" * 32}, token=False)
    check("auth: wrong token -> 401", c == 401, str(c))
    c, j, _ = req("POST", "/api/apps/install", b"x", token=False)
    check("auth: upload without token -> 401", c == 401, str(c))
    c, j, _ = req("GET", "/api/info", token=False)
    check("info is public and reports authorized=false", c == 200 and j.get("authorized") is False, str(j))
    c, j, _ = req("POST", "/api/pair", {"code": "000000"}, token=False)
    check("pair without an open code window is refused", c in (403, 410), "%d %s" % (c, j.get("error")))


def t_counter_cycle():
    uninstall("test.echo")
    c, j, ms = install(build("echo"))
    check("install echo app (no reflash)", c == 200 and j.get("ok"), "%d %s %.0f ms" % (c, j.get("message"), ms))
    req("POST", "/api/apps/launch?id=test.echo")
    s = wait_state("test.echo", ("running",))
    check("echo launches", s["app"]["state"] == "running", s["app"]["state"])
    for _ in range(3):
        key("a", "click")
        time.sleep(0.25)
    time.sleep(0.5)
    log = req("GET", "/api/log")[1]["log"].rsplit("echo init n=0", 1)[-1]
    check("A click reaches the app (on_key a click)", log.count("key a click") == 3, "%d clicks logged" % log.count("key a click"))
    check("A down/up reach the app around each click", log.count("key a down") == 3 and log.count("key a up") == 3)
    key("b", "click")
    time.sleep(0.4)
    log = req("GET", "/api/log")[1]["log"]
    check("B click reaches the app", "key b click" in log)
    key("b", "L")  # hold B > 1 s: system exit
    s = wait_state("", ())
    check("B hold exits to the launcher", s["app"]["id"] == "" and s["screen"] in ("launcher", "applist"), s["screen"])
    log = req("GET", "/api/log")[1]["log"]
    check("on_exit ran and saved", "echo exit n=3" in log, log.strip().splitlines()[-1] if log else "")
    check("B hold did not deliver a B click first", log.count("key b click") == 1, "%d" % log.count("key b click"))
    req("POST", "/api/apps/launch?id=test.echo")
    wait_state("test.echo", ("running",))
    time.sleep(0.3)
    log = req("GET", "/api/log")[1]["log"]
    check("store persisted across launches (n=3)", "echo init n=3" in log)
    key("b", "L")
    wait_state("", ())
    apps = req("GET", "/api/apps")[1]["apps"]
    e = [a for a in apps if a["id"] == "test.echo"]
    check("app listed with data bytes > 0", e and e[0]["data_bytes"] > 0, str(e[0]["data_bytes"] if e else None))
    c, j, _ = uninstall("test.echo", keep=False)
    check("uninstall (delete data)", c == 200, str(j))
    c, j, _ = req("POST", "/api/apps/launch?id=test.echo")
    check("launching a removed app -> 404", c == 404, str(c))


def run_bad(app, want_fail, want_text, timeout=8):
    fail_kinds = (want_fail,) if isinstance(want_fail, str) else want_fail
    messages = (want_text,) if isinstance(want_text, str) else want_text
    data = build(app)
    m, _ = mapk.parse(data) if want_fail != "install" else (None, None)
    c, j, _ = install(data)
    if not check("install %s" % app, c == 200, "%d %s" % (c, j.get("message"))):
        return
    app_id = j["id"]
    t0 = time.time()
    req("POST", "/api/apps/launch?id=" + app_id)
    end = time.time() + timeout
    err, s = "", {}
    while time.time() < end:  # the app's own error log is the failure signal
        err = errors(app_id)
        if err:
            break
        time.sleep(0.2)
    dt = time.time() - t0
    time.sleep(0.3)
    s = status()
    check("%s -> error page (%s)" % (app, want_fail), s["screen"] == "error" and any(k in err for k in fail_kinds),
          "%.1f s; %s" % (dt, err.strip().splitlines()[-1] if err else "no error recorded"))
    if want_text:
        check("%s message mentions '%s'" % (app, want_text), any(m in err for m in messages))
    key("b", "c")  # leave the error page
    time.sleep(0.4)
    check("%s: B leaves the error page" % app, status()["screen"] != "error")
    uninstall(app_id)


def t_bad_scripts():
    run_bad("bad_syntax", "syntax", "main.lua:")
    run_bad("bad_runtime", "runtime", "main.lua:4")
    run_bad("bad_loop", "timeout", "time budget")
    run_bad("bad_pcall_loop", "timeout", "time budget")
    run_bad("bad_memory", "memory", "")
    run_bad("bad_bigstring", "memory", "")
    # Either the bounded matcher or the stricter wall-time budget may win.
    run_bad("bad_pattern", ("runtime", "timeout"), ("pattern too complex", "time budget"))


def t_bad_packages():
    good = build("echo")
    c, j, _ = install(build("bad_api"))
    check("API 2 package rejected", c == 400 and j.get("error") == "incompatible_api", "%d %s" % (c, j.get("message")))
    bad = good[:-1] + bytes([good[-1] ^ 1])
    c, j, _ = install(bad)
    check("checksum error rejected", c == 400 and j.get("error") == "checksum", "%d %s" % (c, j.get("error")))
    man = {"id": "t.path", "name": "P", "version": "1.0.0", "api": 1}
    files = [("main.lua", b"x=1"), ("../evil.lua", b"y=1")]
    man["files"] = [{"path": p, "size": len(b), "sha256": hashlib.sha256(b).hexdigest()} for p, b in files]
    c, j, _ = install(mapk.assemble(man, [b for _, b in files]))
    check("illegal path rejected", c == 400 and j.get("error") == "bad_manifest", "%d %s" % (c, j.get("message")))
    c, j, _ = install(b"\0" * (300 * 1024))
    check("oversize upload (300 KB) rejected before reading", c == 413, "%d %s" % (c, j.get("message")))
    c, j, _ = install(b"GARBAGE" * 100)
    check("garbage rejected", c == 400 and j.get("error") == "bad_header", "%d %s" % (c, j.get("error")))
    big = {"id": "t.big", "name": "B", "version": "1.0.0", "api": 1, "desc": "x"}
    c, j, _ = install(b"MAPK\x01\x00\x00\x00" + (8000).to_bytes(4, "little") + b"{" * 8000)
    check("oversized manifest rejected", c == 400 and j.get("error") == "bad_header", "%d %s" % (c, j.get("message")))
    # interrupted upload: announce 1906+ bytes, send half, close the socket
    s0 = status()
    sock = socket.create_connection((HOST, 80), timeout=10)
    hdr = ("POST /api/apps/install HTTP/1.1\r\nHost: %s\r\nX-Desk-Token: %s\r\n"
           "Content-Type: application/octet-stream\r\nContent-Length: %d\r\n\r\n" % (HOST, TOKEN, len(good)))
    sock.sendall(hdr.encode() + good[: len(good) // 2])
    time.sleep(0.5)
    sock.close()
    time.sleep(12)  # device recv timeout is 10 s
    apps = [a["id"] for a in req("GET", "/api/apps")[1]["apps"]]
    s1 = status()
    check("interrupted upload leaves nothing installed", "test.echo" not in apps, str(apps))
    check("device still serves after an interrupted upload", s1["uptime_s"] >= s0["uptime_s"])


def t_busy_and_measure():
    c, j, _ = install(build("busy_ok"))
    req("POST", "/api/apps/launch?id=test.busy")
    s = wait_state("test.busy", ("running",))
    time.sleep(6)
    s = status()
    check("150 ms/frame app keeps running (under budget)", s["app"]["state"] == "running", s["app"]["state"])
    key("b", "L")
    s = wait_state("", (), seconds=5)
    check("B hold exits a busy app", s["app"]["id"] == "", s["screen"])
    uninstall("test.busy")


def t_concurrent_measure():
    """Upload repeatedly while the counter runs; record heap and frame data."""
    data = mapk.build(os.path.join(DESK, "apps", "counter"))
    install(data)
    req("POST", "/api/apps/launch?id=demo.counter")
    wait_state("demo.counter", ("running",))
    upload_ms, worst = [], None
    for i in range(10):
        key("a", "click")
        c, j, ms = install(build("echo"))
        upload_ms.append(ms)
        s = status()
        worst = s if worst is None or s["heap"]["free"] < worst["heap"]["free"] else worst
        uninstall("test.echo")
    time.sleep(6)
    s = status()
    check("counter still running after 10 uploads", s["app"]["id"] == "demo.counter" and s["app"]["state"] == "running")
    print("[MEASURE] uploads: avg %.0f ms max %.0f ms; worst heap free=%d max_alloc=%d min_free=%d; "
          "app fps=%.1f update=%d us draw=%d us flush=%d us" % (
              sum(upload_ms) / len(upload_ms), max(upload_ms), worst["heap"]["free"], worst["heap"]["max_alloc"],
              worst["heap"]["min_free"], s["app"]["fps10"] / 10, s["app"]["update_us"], s["app"]["draw_us"],
              s["app"]["flush_us"]))
    check("heap during upload+run: free >= 60 KB and max_alloc >= 32 KB",
          worst["heap"]["free"] >= 60000 and worst["heap"]["max_alloc"] >= 32768)
    key("b", "L")
    wait_state("", ())


def t_lifecycle(cycles=30):
    """B2: launch/exit the same app repeatedly; free heap must return to baseline."""
    uninstall("test.echo")
    install(build("echo"))
    frees = []
    ok_cycles = 0
    for i in range(cycles):
        req("POST", "/api/apps/launch?id=test.echo")
        s = wait_state("test.echo", ("running",), seconds=5)
        running = s["app"]["state"] == "running"
        key("a", "click")
        time.sleep(0.3)
        key("b", "L")
        s = wait_state("", (), seconds=5)
        time.sleep(1.1)  # next status snapshot after the VM is gone
        s = status()
        if running and s["app"]["id"] == "":
            ok_cycles += 1
        frees.append(s["heap"]["free"])
    n = len(frees)
    xs = range(n)
    mx, my = sum(xs) / n, sum(frees) / n
    slope = sum((x - mx) * (y - my) for x, y in zip(xs, frees)) / sum((x - mx) ** 2 for x in xs)
    print("[MEASURE] lifecycle free heap after exit: first %d last %d min %d max %d slope %+.1f B/cycle" % (
        frees[0], frees[-1], min(frees), max(frees), slope))
    print("[MEASURE] series: " + " ".join(str(f) for f in frees))
    check("lifecycle: %d/%d launch+exit cycles completed" % (ok_cycles, cycles), ok_cycles == cycles)
    check("lifecycle: free heap back to baseline (+-1 KB)", abs(frees[-1] - frees[0]) <= 1024,
          "%d -> %d" % (frees[0], frees[-1]))
    check("lifecycle: no downward heap trend (slope > -8 B/cycle)", slope > -8, "%+.1f" % slope)
    log = req("GET", "/api/log")[1]["log"]
    check("lifecycle: store kept across cycles", "echo init n=%d" % (cycles - 1) in log, log.strip().splitlines()[-1] if log else "")
    uninstall("test.echo")


def t_storage_isolation():
    """Two installed apps keep independent values and enforce their own quota."""
    ids = ("test.storealpha", "test.storebeta")
    for app_id in ids:
        uninstall(app_id)
    try:
        for index, app_id in enumerate(ids):
            src = ("function init() assert(store.get('owner') == nil) "
                   "store.set('owner', '%s') "
                   "local ok = pcall(store.set, 'large', string.rep('x', 1024)) "
                   "assert(not ok) assert(store.get('large') == nil) store.save() "
                   "print('storage quota ok %s') end\n"
                   "function draw() gfx.clear(0) end\n" % (app_id, app_id)).encode()
            man = {"id": app_id, "name": "Store check", "version": "1.0.0", "api": 1,
                   "storage_kb": 1,
                   "files": [{"path": "main.lua", "size": len(src), "sha256": hashlib.sha256(src).hexdigest()}]}
            c, j, _ = install(mapk.assemble(man, [src]))
            check("storage fixture installed " + app_id, c == 200, str(j.get("error")))
            req("POST", "/api/apps/launch?id=" + app_id)
            s = wait_state(app_id, ("running",))
            log = req("GET", "/api/log")[1].get("log", "")
            check("private fresh store and quota " + app_id,
                  s["app"]["state"] == "running" and ("storage quota ok " + app_id) in log)
            key("b", "L")
            wait_state("", ())
        for app_id in ids:
            src = ("function init() assert(store.get('owner') == '%s') "
                   "print('private persisted %s') end function draw() gfx.clear(0) end" % (app_id, app_id)).encode()
            man = {"id": app_id, "name": "Store check", "version": "1.0.1", "api": 1, "storage_kb": 1,
                   "files": [{"path": "main.lua", "size": len(src), "sha256": hashlib.sha256(src).hexdigest()}]}
            c, _, _ = install(mapk.assemble(man, [src]))
            req("POST", "/api/apps/launch?id=" + app_id)
            s = wait_state(app_id, ("running",))
            log = req("GET", "/api/log")[1].get("log", "")
            check("update preserves isolated store " + app_id,
                  c == 200 and s["app"]["state"] == "running" and ("private persisted " + app_id) in log)
            key("b", "L")
            wait_state("", ())
    finally:
        for app_id in ids:
            uninstall(app_id)


TESTS = {"auth": t_auth, "lifecycle": t_lifecycle, "cycle": t_counter_cycle, "bad_scripts": t_bad_scripts, "bad_packages": t_bad_packages,
         "busy": t_busy_and_measure, "concurrent": t_concurrent_measure, "storage": t_storage_isolation}


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--only", default="")
    a = ap.parse_args()
    names = a.only.split(",") if a.only else list(TESTS)
    s0 = status()
    print("[api_test] host %s fw %s uptime %d s reset '%s'" % (HOST, s0["fw"], s0["uptime_s"], s0["boot"]["reason"]))
    for n in names:
        print("--- %s" % n)
        TESTS[n]()
    s1 = status()
    check("device did not restart during the run", s1["uptime_s"] > s0["uptime_s"] and
          s1["boot"]["reason"] == s0["boot"]["reason"], "uptime %d -> %d" % (s0["uptime_s"], s1["uptime_s"]))
    failed = [r for r in RESULTS if not r[1]]
    print("[api_test] END passed=%d expected=%d" % (len(RESULTS) - len(failed), len(RESULTS)))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
