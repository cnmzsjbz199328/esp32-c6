#!/usr/bin/env python3
"""E2: compare device Lua sin/cos against serialized binary32 reference bits.

Uses the normal authenticated package API; never opens the serial port.
DESK_HOST=192.168.0.104 python Desk/tools/math_probe.py
"""
import hashlib
import math
import os
import random
import struct
import sys
import time

sys.path.insert(0, os.path.join(os.path.dirname(__file__), "..", "test"))
import api_test as api
import mapk


def f32(x):
    return struct.unpack("<f", struct.pack("<f", x))[0]


def bits(x):
    return struct.unpack("<I", struct.pack("<f", x))[0]


def main():
    rng = random.Random(0xC6)
    values = [f32(rng.uniform(-1048576, 1048576)) for _ in range(256)]
    values += [0.0, -0.0, 128.0, -128.0, 1048576.0, -1048576.0, 1048576.125]
    for n in (82, 101, 1000, 12345, 300000, 667544):
        x = f32(n * math.pi / 2)
        for b in (bits(x) - 1, bits(x), bits(x) + 1):
            v = struct.unpack("<f", struct.pack("<I", b))[0]
            values += [v, -v]
    source = r"""local worst, cases = 0, 0
local function encoded(x)
    local a,b,c,d = string.byte(string.pack('<f', x), 1, 4)
    return a | (b << 8) | (c << 16) | (d << 24)
end
local function check_one(value, magnitude, sign)
    local b = encoded(value)
    local distance = math.abs((b & 0x7fffffff) - magnitude)
    assert(((b >> 31) & 1) == sign and distance <= 2, 'trig mismatch case '..cases)
    worst = math.max(worst, distance)
end
local function check(x, sm, ss, cm, cs)
    cases = cases + 1
    check_one(math.sin(x), sm, ss)
    check_one(math.cos(x), cm, cs)
end
function init()
"""
    for x in values:
        s, c = bits(f32(math.sin(x))), bits(f32(math.cos(x)))
        literal = "-0.0" if x == 0 and math.copysign(1, x) < 0 else format(x, ".9g")
        source += "check(%s,%d,%d,%d,%d)\n" % (literal, s & 0x7fffffff, s >> 31, c & 0x7fffffff, c >> 31)
    source += "assert(math.sin(math.huge) ~= math.sin(math.huge))\n"
    source += "print('MATH_PROBE cases='..cases..' worst_ulp='..worst) end\n"
    source += "function draw() gfx.clear(0) gfx.text('MATH PASS',30,60,65535) end\n"
    payload = source.encode()
    app_id = "test.mathprobe"
    manifest = dict(id=app_id, name="Math probe", version="1.0.0", api=1, mem_kb=128,
                    files=[dict(path="main.lua", size=len(payload), sha256=hashlib.sha256(payload).hexdigest())])
    try:
        code, result, _ = api.install(mapk.assemble(manifest, [payload]))
        if code != 200 or not result.get("ok"):
            raise RuntimeError("math probe installation failed")
        api.req("POST", "/api/apps/launch?id=" + app_id)
        time.sleep(2)
        status = api.status()
        logs = api.req("GET", "/api/log")[1].get("log", "")
        lines = [line for line in logs.splitlines() if app_id in line]
        print("\n".join(lines))
        if status.get("app", {}).get("state") != "running" or "MATH_PROBE cases=%d" % len(values) not in logs:
            raise RuntimeError("device math comparison failed")
        print("[MATH_PROBE] PASS pairs=%d tolerance=2 ULP" % len(values))
    finally:
        api.key("b", "L")
        api.wait_state("", ())
        api.uninstall(app_id)


if __name__ == "__main__":
    main()
