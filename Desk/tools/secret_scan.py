#!/usr/bin/env python3
"""D8: check that the Wi-Fi password appears nowhere in logs or API answers.

  DESK_HOST=192.168.0.104 ~/.venvs/esp32-c6/bin/python Desk/tools/secret_scan.py [--serial-seconds 20]

For the board owner to run on their own computer. The password is read with
getpass (not echoed, not stored, not printed, not sent anywhere). The script
looks for it, as plain text, hex and base64, in:
  - every file under Desk/logs/ (recursively)
  - the answers of GET /api/status, /api/settings, /api/log, /api/apps, /api/info
  - a fresh listen-only serial capture (default 20 s, kept only in memory)
It prints only the places scanned and the number of hits per place.
"""
import argparse
import base64
import getpass
import os
import sys
import time
import urllib.request

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", ".."))
HOST = os.environ.get("DESK_HOST", "192.168.0.104")


def forms(pw):
    b = pw.encode()
    out = {b, b.hex().encode(), b.hex().upper().encode(), base64.b64encode(b).rstrip(b"=")}
    return [f for f in out if len(f) >= 4]


def hits(blob, needles):
    return sum(blob.count(n) for n in needles)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--serial-seconds", type=float, default=20.0)
    a = ap.parse_args()
    pw = getpass.getpass("Wi-Fi password (not shown, not saved): ")
    if len(pw) < 8:
        print("password shorter than 8 characters; nothing scanned")
        return 2
    needles = forms(pw)
    del pw
    total = 0
    incomplete = False
    files = 0
    for d, _, names in os.walk(os.path.join(ROOT, "Desk", "logs")):
        for n in names:
            p = os.path.join(d, n)
            try:
                h = hits(open(p, "rb").read(), needles)
            except OSError:
                incomplete = True
                continue
            files += 1
            if h:
                print("HIT %d in %s" % (h, os.path.relpath(p, ROOT)))
            total += h
    print("scanned %d files under Desk/logs" % files)
    token = open(os.path.join(ROOT, "build", "desk_token")).read().strip()
    for path in ("/api/status", "/api/settings", "/api/log", "/api/apps", "/api/info"):
        try:
            r = urllib.request.Request("http://%s%s" % (HOST, path), headers={"X-Desk-Token": token})
            body = urllib.request.urlopen(r, timeout=15).read()
            h = hits(body, needles)
            print("%-14s %d bytes, hits %d" % (path, len(body), h))
            total += h
        except Exception as e:  # noqa: BLE001
            incomplete = True
            print("%-14s not checked (%s)" % (path, type(e).__name__))
    if a.serial_seconds > 0:
        sys.path.insert(0, os.path.join(ROOT, "SelfTest", "tools"))
        import serial_capture as sc
        port = "/dev/" + sorted(p for p in os.listdir("/dev") if p.startswith("cu.usbmodem"))[0]
        s = sc.open_port(port, time.time() + 5)
        buf = b""
        if s is not None:
            end = time.time() + a.serial_seconds
            while time.time() < end:
                buf += s.read(4096)
            sc.close_quietly(s)
            incomplete |= not buf
            h = hits(buf, needles)
            print("serial %s: %d bytes in %.0f s, hits %d" % (port, len(buf), a.serial_seconds, h))
            total += h
        else:
            incomplete = True
            print("serial not checked (port busy)")
    if a.serial_seconds <= 0:
        incomplete = True
    if incomplete:
        print("RESULT: INCOMPLETE - required sources were not fully checked")
        return 2
    print("RESULT: %s (total hits %d)" % ("PASS - password not found" if total == 0 else "FAIL - see HIT lines",
                                          total))
    return 0 if total == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
