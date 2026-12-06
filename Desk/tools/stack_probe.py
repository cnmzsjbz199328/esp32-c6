#!/usr/bin/env python3
"""Measure loop-task C-stack use of deep Lua nesting on the device.

For each probe: restart the board (RTS), install a generated app, launch it,
read `[MEM] ... loop_stack_free=` (FreeRTOS high-water mark: lowest free stack
since boot) and the reset reason. Writes everything to a log.

    DESK_HOST=192.168.0.104 python Desk/tools/stack_probe.py LOG parse:20 parse:40 pcall:10 pcall:20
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


def api(method, path, data=None, timeout=20):
    r = urllib.request.Request("http://%s%s" % (HOST, path), data=data, method=method,
                               headers={"X-Desk-Token": TOKEN, "Content-Type": "application/octet-stream"})
    try:
        with urllib.request.urlopen(r, timeout=timeout) as resp:
            return json.loads(resp.read() or b"{}")
    except Exception as e:  # noqa: BLE001
        return {"error": str(e)}


def source(kind, n):
    if kind == "parse":
        body = "local v = " + "(" * n + "1" + ")" * n + "\n"
        return body + "function init() print('probe ok', v) end\nfunction draw() gfx.clear(0) end\n"
    if kind == "pcall":
        return ("local function nest(k) if k == 0 then return 1 end local ok, r = pcall(nest, k - 1) "
                "if not ok then error(r, 0) end return r end\n"
                "function init() print('probe ok', nest(%d)) end\nfunction draw() gfx.clear(0) end\n" % n)
    if kind == "gsub":  # C -> Lua callback recursion through string.gsub
        return ("local function n(k) if k == 0 then return 1 end local r string.gsub('a', 'a', function() r = n(k - 1) end) return r end\n"
                "function init() print('probe ok', n(%d)) end\nfunction draw() gfx.clear(0) end\n" % n)
    if kind == "sort":  # C -> Lua comparator recursion through table.sort
        return ("local function n(k) if k == 0 then return 1 end local r table.sort({2, 1}, function(a, b) r = r or n(k - 1) return a < b end) return r end\n"
                "function init() print('probe ok', n(%d)) end\nfunction draw() gfx.clear(0) end\n" % n)
    if kind == "tostring":  # metamethod recursion through tostring
        return ("local d = 0 local mt = {} mt.__tostring = function(t) d = d + 1 if d >= %d then return 'x' end return tostring(setmetatable({}, mt)) end\n"
                "function init() print('probe ok', tostring(setmetatable({}, mt))) end\nfunction draw() gfx.clear(0) end\n" % n)
    if kind == "match":  # pattern-matcher recursion: n optional items then n literals
        return ("local s = string.rep('a', %d)\nlocal p = string.rep('a?', %d) .. s\n"
                "function init() print('probe ok', (string.find(s, p))) end\nfunction draw() gfx.clear(0) end\n" % (n, n))
    if kind == "call":  # plain Lua->Lua recursion (should not use C stack)
        return ("local function f(k) if k == 0 then return 0 end return 1 + f(k - 1) end\n"
                "function init() print('probe ok', f(%d)) end\nfunction draw() gfx.clear(0) end\n" % n)
    raise SystemExit("unknown probe " + kind)


def serial_lines(port, send, seconds):
    s = devtool.open_port(port)
    out = b""
    try:
        if send:
            s.write(send)
        end = time.time() + seconds
        while time.time() < end:
            out += s.read(1024)
    finally:
        s.close()
    return out.decode("utf-8", "replace")


def main():
    log = open(sys.argv[1], "w")
    port = devtool.default_port()
    for spec in sys.argv[2:]:
        kind, n = spec.split(":")
        n = int(n)
        # fresh boot so the high-water mark belongs to this probe only
        s = devtool.open_port(port)
        s.rts = True
        time.sleep(0.1)
        s.rts = False
        s.close()
        time.sleep(9)
        man = {"id": "probe.%s%d" % (kind, n), "name": "Probe", "version": "1.0.0", "api": 1}
        src = source(kind, n).encode()
        import hashlib
        man["files"] = [{"path": "main.lua", "size": len(src), "sha256": hashlib.sha256(src).hexdigest()}]
        r = api("POST", "/api/apps/install", mapk.assemble(man, [src]))
        base = serial_lines(port, b"m", 1.5)
        api("POST", "/api/apps/launch?id=" + man["id"])
        time.sleep(2.5)
        after = serial_lines(port, b"m", 1.5)
        st = api("GET", "/api/status")
        lg = api("GET", "/api/log").get("log", "")
        def free(t):
            m = re.findall(r"loop_stack_free=(\d+)", t)
            return int(m[-1]) if m else None
        line = "%-12s install=%s base_free=%s after_free=%s reset=%s uptime=%s ok=%s last=%s" % (
            spec, r.get("ok"), free(base), free(after), st.get("boot", {}).get("reason"), st.get("uptime_s"),
            "probe ok" in lg, (lg.strip().splitlines() or [""])[-1][:90])
        print(line)
        log.write(line + "\n" + base + "\n" + after + "\n")
        api("POST", "/api/key?k=b&g=L")
        time.sleep(1.5)
        api("POST", "/api/apps/uninstall?id=%s&keep_data=0" % man["id"])
    log.close()


if __name__ == "__main__":
    main()
