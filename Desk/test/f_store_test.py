#!/usr/bin/env python3
"""Phase F device checks over the LAN API (E2) plus on-device store screenshots.

  DESK_HOST=192.168.0.104 python Desk/test/f_store_test.py [--port /dev/cu.usbmodemXXXX]

Needs the F firmware (built-in games embedded). Covers the F5 items the
phase-A negative tests (api_test.t_bad_packages) do not: downgrade refused,
failed update keeps the old version running, uninstall keep/delete data,
built-in restore via /api/apps/install_builtin; F3 store list/detail/confirm
screens via injected keys + serial screenshots. Uses desk.dino as the subject
and leaves it installed at the source built-in version with fresh data at the end.
"""
import argparse
import json
import os
import shutil
import subprocess
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(HERE, "..", "tools"))
import api_test as a  # noqa: E402
import mapk  # noqa: E402

DINO = os.path.join(HERE, "..", "apps", "dino")
fails = 0
SHOT_TAG = time.strftime("%Y%m%d_%H%M%S")


def check(name, ok, detail=""):
    global fails
    fails += 0 if ok else 1
    print("[%s] %s %s" % ("PASS" if ok else "FAIL", name, detail), flush=True)


def pkg(version, corrupt=False):
    tmp = tempfile.mkdtemp(prefix="desk_f_")
    dst = os.path.join(tmp, "dino")
    shutil.copytree(DINO, dst)
    meta = json.load(open(os.path.join(dst, "app.json")))
    meta["version"] = version
    json.dump(meta, open(os.path.join(dst, "app.json"), "w"))
    data = bytearray(mapk.build(dst))
    shutil.rmtree(tmp)
    if corrupt:
        data[len(data) // 2] ^= 0xFF   # inside a file body: header/manifest still parse
    return bytes(data)


def apps():
    j = a.req("GET", "/api/apps")[1]
    return {x["id"]: x for x in j.get("apps", [])}, j


def open_store(port):
    """Step the launcher with B until its serial line says STORE, then open it."""
    import serial
    s = serial.Serial()
    s.port, s.baudrate, s.timeout = port, 115200, 0.1
    s.dtr, s.rts = True, False   # same no-reset open as SelfTest/tools/serial_capture.py
    s.open()
    s.dtr = False
    try:
        for _ in range(7):
            s.reset_input_buffer()
            a.key("b", "c")
            end, buf = time.time() + 1.2, b""
            while time.time() < end:
                buf += s.read(256)
            if b"launcher -> STORE" in buf:
                a.key("a", "c")
                return True
        return False
    finally:
        s.close()


def shot(port, name):
    subprocess.run([sys.executable, "SelfTest/tools/serial_screenshot.py", port, "Desk/docs/device/%s_%s.png" % (SHOT_TAG,name)],
                   check=True, timeout=25)


def main():
    global SHOT_TAG
    ap = argparse.ArgumentParser()
    ap.add_argument("--port", default=None)
    ap.add_argument("--tag", default=SHOT_TAG)
    args = ap.parse_args()
    SHOT_TAG = args.tag
    base_version = json.load(open(os.path.join(DINO,"app.json")))["version"]
    major,minor,patch = map(int,base_version.split('.'))
    v1,v2,v3 = ["%d.%d.%d" % (major,minor,patch+n) for n in (1,2,3)]
    port = args.port or "/dev/" + sorted(p for p in os.listdir("/dev") if p.startswith("cu.usbmodem"))[0]

    have, j = apps()
    check("built-ins listed", set(j.get("builtin", [])) >= {"desk.dino", "desk.plane"}, str(j.get("builtin")))
    if "desk.dino" in have and have["desk.dino"]["version"] != base_version:
        a.req("POST","/api/apps/uninstall?id=desk.dino&keep_data=1")
        have.pop("desk.dino")
    if "desk.dino" not in have:
        a.req("POST", "/api/apps/install_builtin?id=desk.dino")
    # Give dino some saved data so keep/delete is observable.
    a.req("POST", "/api/apps/launch?id=desk.dino")
    a.wait_state("desk.dino", ("running",), seconds=6)
    time.sleep(1.0)
    a.key("b", "L")
    a.wait_state("", (), seconds=6)
    time.sleep(1.1)

    # Version rules and failed update.
    c, j, _ = a.req("POST", "/api/apps/install", pkg(v2))
    check("update %s -> %s" % (base_version,v2), c == 200, "%d %s" % (c, j.get("error")))
    c, j, _ = a.req("POST", "/api/apps/install", pkg(v1))
    check("downgrade %s -> %s refused" % (v2,v1), c in (400, 409) and j.get("error") == "downgrade", "%d %s" % (c, j.get("error")))
    c, j, _ = a.req("POST", "/api/apps/install", pkg(v3, corrupt=True))
    check("corrupt update refused", c == 400 and j.get("error") in ("checksum", "file_checksum"), "%d %s" % (c, j.get("error")))
    have, _ = apps()
    check("old version kept after failed update", have.get("desk.dino", {}).get("version") == v2,
          str(have.get("desk.dino", {}).get("version")))
    a.req("POST", "/api/apps/launch?id=desk.dino")
    s = a.wait_state("desk.dino", ("running",), seconds=6)
    check("kept version still launches", s["app"]["state"] == "running")
    a.key("b", "L"); a.wait_state("", (), seconds=6); time.sleep(1.1)

    # Uninstall keeping data, built-in restore, data still there; then delete data.
    data_before = apps()[0]["desk.dino"]["data_bytes"]
    c, j, _ = a.req("POST", "/api/apps/uninstall?id=desk.dino&keep_data=1")
    check("uninstall keep data", c == 200, str(c))
    _, j = apps()
    check("removed built-in offered for restore", "desk.dino" in j.get("builtin", []))
    c, j, _ = a.req("POST", "/api/apps/install_builtin?id=desk.dino")
    check("restore built-in via API", c == 200, "%d %s" % (c, j))
    have, _ = apps()
    check("restored as built-in %s with kept data" % base_version, have.get("desk.dino", {}).get("version") == base_version
          and have["desk.dino"]["source"] == "builtin" and have["desk.dino"]["data_bytes"] == data_before,
          "%s data %s->%s" % (have.get("desk.dino", {}).get("version"), data_before,
                              have.get("desk.dino", {}).get("data_bytes")))
    c, j, _ = a.req("POST", "/api/apps/install_builtin?id=demo.nothing")
    check("install_builtin rejects non-built-in ids", c == 400, str(c))
    c, j, _ = a.req("POST", "/api/apps/uninstall?id=desk.dino&keep_data=0")
    check("uninstall delete data", c == 200, str(c))

    # F3: device store screens (dino is now restorable, so the list shows a "+" row).
    check("on the launcher", a.status()["screen"] == "launcher", a.status()["screen"])
    check("launcher stepped to STORE", open_store(port))
    time.sleep(1.2)
    check("store screen open", a.status()["screen"] == "store", a.status()["screen"])
    shot(port, "f_store_list")
    n = len(apps()[0]) + 1   # row 0 is "Online catalog" since phase G
    for _ in range(n):
        a.key("b", "c"); time.sleep(0.3)                       # move to the first "+" restore row
    shot(port, "f_store_restore_row")
    a.key("a", "c"); time.sleep(2.5)                           # restore on the device
    have, _ = apps()
    check("restore from the device store", "desk.dino" in have and have["desk.dino"]["data_bytes"] == 0,
          str(have.get("desk.dino")))
    a.key("a", "l"); time.sleep(0.3)                           # previous row
    a.key("a", "c"); time.sleep(1.0)
    st = a.status()["screen"]
    check("detail page opens", st == "store_detail", st)
    shot(port, "f_store_detail")
    a.key("b", "c"); time.sleep(0.8)
    check("uninstall confirm opens", a.status()["screen"] == "store_confirm")
    shot(port, "f_store_confirm")
    a.key("b", "c"); a.key("b", "c"); time.sleep(0.3)          # select Cancel
    a.key("a", "c"); time.sleep(0.8)
    check("cancel returns to detail", a.status()["screen"] == "store_detail")
    a.key("b", "L"); time.sleep(1.2)
    a.key("b", "L"); time.sleep(1.2)
    print("[f_store] END %s" % ("all checks passed" if not fails else "%d failed" % fails), flush=True)
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
