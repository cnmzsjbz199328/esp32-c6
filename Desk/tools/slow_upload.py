#!/usr/bin/env python3
"""Hold a package upload half-way so a person can remove power mid-install (H10 prep).

  DESK_HOST=192.168.0.104 ~/.venvs/esp32-c6/bin/python Desk/tools/slow_upload.py install-base
  DESK_HOST=192.168.0.104 ~/.venvs/esp32-c6/bin/python Desk/tools/slow_upload.py hold [--fraction 0.5]
  DESK_HOST=192.168.0.104 ~/.venvs/esp32-c6/bin/python Desk/tools/slow_upload.py check

The package is app `test.h10` (the counter app plus two 96 KB padding files,
about 194 KB, under the 256 KB limit). `install-base` installs version 1.0.0
normally. `hold` sends version 1.0.1: the headers and --fraction of the body,
then one byte every 3 s (the device gives up after 3 x 10 s of silence), so
the upload stays in the device's receive/staging phase until the power is cut
or Ctrl-C is pressed. No time window: the person cuts power whenever ready.
While it holds, the phone page does not answer (the HTTP server handles one
request at a time). `check` (after power returns) prints the installed
version of test.h10 and launches it; expected: 1.0.0, launches, nothing
half-installed.

A human power cut can only land in the receive phase; the millisecond
staging -> rename -> commit steps are covered by host fault injection
(`repo_test` fail_after_step), not by this tool.
"""
import argparse
import json
import os
import shutil
import socket
import sys
import tempfile
import time
import urllib.request

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", ".."))
sys.path.insert(0, HERE)
import mapk  # noqa: E402

HOST = os.environ.get("DESK_HOST", "192.168.0.104")
TOKEN = open(os.path.join(ROOT, "build", "desk_token")).read().strip()
APP_ID = "test.h10"


def package(version):
    d = tempfile.mkdtemp(prefix="desk_h10_")
    dst = os.path.join(d, "h10")
    shutil.copytree(os.path.join(ROOT, "Desk", "apps", "counter"), dst)
    m = json.load(open(os.path.join(dst, "app.json")))
    m.update({"id": APP_ID, "name": "H10 test", "version": version})
    json.dump(m, open(os.path.join(dst, "app.json"), "w"))
    for name in ("pad1.bin", "pad2.bin"):
        with open(os.path.join(dst, name), "wb") as f:
            f.write(os.urandom(96 * 1024))
    data = mapk.build(dst)
    shutil.rmtree(d)
    return data


def api(method, path, body=None, timeout=30):
    h = {"X-Desk-Token": TOKEN}
    if body is not None:
        h["Content-Type"] = "application/octet-stream"
    r = urllib.request.Request("http://%s%s" % (HOST, path), data=body, method=method, headers=h)
    try:
        with urllib.request.urlopen(r, timeout=timeout) as resp:
            return resp.status, json.loads(resp.read() or b"{}")
    except urllib.error.HTTPError as e:
        return e.code, json.loads(e.read() or b"{}")


def installed_version():
    apps = api("GET", "/api/apps")[1].get("apps", [])
    return next((a["version"] for a in apps if a["id"] == APP_ID), None)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("cmd", choices=("install-base", "hold", "check"))
    ap.add_argument("--fraction", type=float, default=0.5)
    a = ap.parse_args()
    if not 0 < a.fraction < 1:
        ap.error("--fraction must be strictly between 0 and 1")
    if a.cmd == "install-base":
        data = package("1.0.0")
        c, j = api("POST", "/api/apps/install", data, timeout=60)
        print("[h10] install %s 1.0.0 (%d bytes): %d %s" % (APP_ID, len(data), c, j.get("message", j.get("error"))))
        return 0 if c == 200 else 1
    if a.cmd == "check":
        v = installed_version()
        print("[h10] installed %s version: %s" % (APP_ID, v))
        c, _ = api("POST", "/api/apps/launch?id=" + APP_ID)
        time.sleep(2)
        s = api("GET", "/api/status")[1]
        print("[h10] launch %d -> app %s state %s; boot reason %s" % (c, s["app"]["id"], s["app"]["state"],
                                                                     s["boot"]["reason"]))
        return 0 if v == "1.0.0" and c == 200 and s["app"]["id"] == APP_ID and s["app"]["state"] == "running" else 1
    before = installed_version()
    print("[h10] before: %s %s" % (APP_ID, before))
    if before != "1.0.0":
        print("[h10] install-base 1.0.0 is required before hold")
        return 2
    data = package("1.0.1")
    cut = int(len(data) * a.fraction)
    sock = socket.create_connection((HOST, 80), timeout=15)
    hdr = ("POST /api/apps/install HTTP/1.1\r\nHost: %s\r\nX-Desk-Token: %s\r\n"
           "Content-Type: application/octet-stream\r\nContent-Length: %d\r\n\r\n" % (HOST, TOKEN, len(data)))
    sock.sendall(hdr.encode())
    sent = 0
    while sent < cut:
        n = min(4096, cut - sent)
        sock.sendall(data[sent:sent + n])
        sent += n
        time.sleep(0.05)
    print("[h10] %d of %d bytes sent (%.0f%%); holding the upload open. Cut the power now, whenever ready "
          "(Ctrl-C here aborts the upload instead)." % (sent, len(data), 100.0 * sent / len(data)), flush=True)
    t0 = time.time()
    try:
        while sent < len(data) - 1:
            time.sleep(3)
            sock.sendall(data[sent:sent + 1])
            sent += 1
    except (OSError, socket.timeout) as e:
        print("[h10] connection ended after %.0f s of holding: %s" % (time.time() - t0, e))
    except KeyboardInterrupt:
        print("[h10] aborted by Ctrl-C; closing the connection")
    finally:
        sock.close()
    return 0


if __name__ == "__main__":
    sys.exit(main())
