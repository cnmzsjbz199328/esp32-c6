#!/usr/bin/env python3
"""Phase G device checks: signed LAN catalog -> device fetch/verify/install (E2).

  DESK_HOST=192.168.0.104 python Desk/test/g_catalog_test.py

Runs the reference server on this Mac's Wi-Fi address (LAN only), with a
signing key kept in build/ (git-ignored). Restores the device's catalog
settings at the end. Covers G2 fetch/verify/install, G3 metadata equality,
G4 update detection, G5 truncated download / dropped connection / timeout
keep the old version, G6 wrong key, tampered package, rollback.
"""
import json
import os
import shutil
import subprocess
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", ".."))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(HERE, "..", "tools"))
import api_test as a  # noqa: E402
import catalog  # noqa: E402

PORT = 8765
KEY = os.path.join(ROOT, "build", "catalog_key.pem")
fails = 0


def check(name, ok, detail=""):
    global fails
    fails += 0 if ok else 1
    print("[%s] %s %s" % ("PASS" if ok else "FAIL", name, detail), flush=True)


def lan_ip():
    """This Mac's address on the route to the board (Wi-Fi may be en0 or en1)."""
    import socket
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    try:
        s.connect((a.HOST, 80))
        return s.getsockname()[0]
    finally:
        s.close()


# The server is stdlib-only; /usr/bin/python3 is already allowed through the
# macOS application firewall, the venv/Homebrew Python is not (would prompt).
SERVER_PY = "/usr/bin/python3" if os.path.exists("/usr/bin/python3") else sys.executable


def bumped(src, version):
    d = tempfile.mkdtemp(prefix="desk_g_")
    dst = os.path.join(d, os.path.basename(src))
    shutil.copytree(src, dst)
    m = json.load(open(os.path.join(dst, "app.json")))
    m["version"] = version
    json.dump(m, open(os.path.join(dst, "app.json"), "w"))
    return dst


class Server:
    def __init__(self, www, *flags):
        self.p = subprocess.Popen([SERVER_PY, os.path.join(HERE, "..", "tools", "catalog_server.py"), www,
                                   "--port", str(PORT), *flags], stdout=sys.stdout, stderr=subprocess.STDOUT)
        time.sleep(0.8)

    def __enter__(self):
        return self

    def __exit__(self, *exc):
        self.p.terminate()
        self.p.wait(timeout=5)


def cat_status(wait_busy=True, seconds=30):
    end = time.time() + seconds
    while True:
        j = a.req("GET", "/api/catalog")[1]
        if not (wait_busy and j.get("busy")) or time.time() > end:
            return j
        time.sleep(0.5)


def refresh():
    c = a.req("POST", "/api/catalog/refresh")[0]
    time.sleep(0.5)
    return c, cat_status()


def install(app_id):
    c, j, _ = a.req("POST", "/api/catalog/install?id=" + app_id)
    time.sleep(0.5)
    return c, cat_status(seconds=60)


def installed():
    return {x["id"]: x for x in a.req("GET", "/api/apps")[1].get("apps", [])}


def main():
    if not os.path.exists(KEY):
        subprocess.run([sys.executable, os.path.join(HERE, "..", "tools", "catalog.py"), "keygen", "--key", KEY],
                       check=True, stdout=subprocess.DEVNULL)
    key = catalog.load_key(KEY)
    pub = catalog.pub_hex(key)
    ip = lan_ip()
    check("Mac has a LAN address", ip.count(".") == 3, ip)
    apps = os.path.join(HERE, "..", "apps")
    work = tempfile.mkdtemp(prefix="desk_cat_")
    www = os.path.join(work, "www")
    orig = a.req("GET", "/api/settings")[1]
    orig = orig.get("settings", orig)
    seq0 = int(time.time()) // 60   # monotonic across runs with the same key
    try:
        catalog.publish(key, www, seq0, [bumped(os.path.join(apps, "dino"), "1.1.0"), os.path.join(apps, "counter")])
        url = "http://%s:%d/catalog.json" % (ip, PORT)
        c = a.req("POST", "/api/settings", {"catalog_url": url, "catalog_key": pub})[0]
        check("catalog settings saved", c == 200, str(c))
        with Server(www):
            c, j = refresh()
            check("G2 fetch + signature verified", j.get("verified") and j.get("seq") == seq0, j.get("message"))
            want = {x["id"]: x for x in json.load(open(os.path.join(www, "catalog.json")))["apps"]}
            got = {x["id"]: x for x in j.get("apps", [])}
            same = set(want) == set(got) and all(got[k]["version"] == want[k]["version"] and
                                                 got[k]["size"] == want[k]["size"] for k in want)
            check("G3 device list equals the signed catalog", same, "%s vs %s" % (sorted(got), sorted(want)))
            check("G4 dino 1.1.0 shown as update", got.get("desk.dino", {}).get("state") == "update",
                  str(got.get("desk.dino")))
            c, j = install("demo.counter")
            check("G2 install new app from catalog", installed().get("demo.counter", {}).get("source") == "catalog",
                  j.get("message"))
        old = installed().get("desk.dino", {}).get("version")
        for label, flags in (("truncated download", ["--truncate", "pkgs/"]), ("dropped connection", ["--drop", "pkgs/"]),
                             ("timeout", ["--delay-ms", "12000"])):
            with Server(www, *flags):
                c, j = install("desk.dino")
                v = installed().get("desk.dino", {}).get("version")
                check("G5 %s keeps the old version" % label, v == old and "nothing changed" in j.get("message", ""),
                      "%s | %s" % (v, j.get("message")))
        with Server(www):
            c, j = install("desk.dino")
            check("G4 update installs after the faults", installed().get("desk.dino", {}).get("version") == "1.1.0",
                  j.get("message"))
        # G6 tampered package: valid signed catalog, package bytes changed on the server.
        catalog.publish(key, www, seq0 + 1, [bumped(os.path.join(apps, "plane"), "1.2.0")])
        p = os.path.join(www, "pkgs", "desk.plane-1.2.0.mapk")
        b = bytearray(open(p, "rb").read()); b[-1] ^= 1
        open(p, "wb").write(bytes(b))
        with Server(www):
            refresh()
            c, j = install("desk.plane")
            check("G6 tampered package refused", installed().get("desk.plane", {}).get("version") != "1.2.0",
                  j.get("message"))
        # G6 rollback: an older seq signed with the same key.
        catalog.publish(key, www, seq0 - 1, [os.path.join(apps, "counter")])
        with Server(www):
            c, j = refresh()
            check("G6 rollback refused", "rollback" in j.get("message", ""), j.get("message"))
        # G6 wrong key: catalog signed by another key.
        from cryptography.hazmat.primitives.asymmetric import ec
        catalog.publish(ec.generate_private_key(ec.SECP256R1()), www, seq0 + 5, [os.path.join(apps, "counter")])
        with Server(www):
            c, j = refresh()
            check("G6 wrong key not trusted", "NOT trusted" in j.get("message", ""), j.get("message"))
    finally:
        a.req("POST", "/api/settings", {"catalog_url": orig.get("catalog_url", ""),
                                        "catalog_key": orig.get("catalog_key", "")})
        shutil.rmtree(work, ignore_errors=True)
    print("[g_catalog] END %s" % ("all checks passed" if not fails else "%d failed" % fails), flush=True)
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
