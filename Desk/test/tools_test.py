#!/usr/bin/env python3
"""Tests for Desk/tools (E1). Cross-checks Python-built packages against the
device installer code (repo_test --install helper built by run_host_tests.sh).

Run: ~/.venvs/esp32-c6/bin/python Desk/test/tools_test.py
"""
import hashlib
import json
import os
import subprocess
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
DESK = os.path.dirname(HERE)
sys.path.insert(0, os.path.join(DESK, "tools"))
import mapk  # noqa: E402

HELPER = os.path.join(os.environ.get("OUT", "/tmp/desk_host_build"), "repo_test")


def device_install(data):
    with tempfile.NamedTemporaryFile(suffix=".mapk", delete=False) as f:
        f.write(data)
        path = f.name
    try:
        r = subprocess.run([HELPER, "--install", path], capture_output=True, text=True, timeout=30)
        return r.returncode == 0, r.stdout.strip()
    finally:
        os.unlink(path)


class MapkTest(unittest.TestCase):
    def test_build_all_apps_and_cross_install(self):
        apps = os.path.join(DESK, "apps")
        for name in sorted(os.listdir(apps)):
            src = os.path.join(apps, name)
            if not os.path.isfile(os.path.join(src, "app.json")):
                continue
            data = mapk.build(src)
            m, files = mapk.parse(data)
            self.assertEqual(m["files"][0]["path"], m.get("entry", "main.lua"))
            if os.path.exists(HELPER):
                ok, out = device_install(data)
                self.assertTrue(ok, "%s: %s" % (name, out))

    def test_negative_packages_rejected_by_both(self):
        base = {"id": "t.neg", "name": "N", "version": "1.0.0", "api": 1}

        def pkg(extra, files):
            man = dict(base, **extra)
            man["files"] = [{"path": p, "size": len(b), "sha256": hashlib.sha256(b).hexdigest()} for p, b in files]
            return mapk.assemble(man, [b for _, b in files])

        cases = {
            "illegal path": pkg({}, [("main.lua", b"x"), ("../x.lua", b"y")]),
            "api": pkg({"api": 3}, [("main.lua", b"x")]),
            "caps": pkg({"caps": ["net"]}, [("main.lua", b"x")]),
            "entry": pkg({"entry": "nope.lua"}, [("main.lua", b"x")]),
        }
        good = pkg({}, [("main.lua", b"x")])
        cases["checksum"] = good[:-1] + bytes([good[-1] ^ 1])
        cases["truncated"] = good[:-10]
        # Phase F additions (F1): every manifest/file rule the device enforces.
        cases["bad id"] = pkg({"id": "Bad Id"}, [("main.lua", b"x")])
        cases["bad version"] = pkg({"version": "1.0"}, [("main.lua", b"x")])
        cases["mem_kb range"] = pkg({"mem_kb": 4096}, [("main.lua", b"x")])
        cases["desc non-ascii"] = pkg({"desc": "café"}, [("main.lua", b"x")])
        cases["duplicate path"] = pkg({}, [("main.lua", b"x"), ("main.lua", b"x")])
        cases["too many files"] = pkg({}, [("main.lua", b"x")] + [("f%02d.txt" % i, b"y") for i in range(16)])
        man = dict(base, files=[{"path": "main.lua", "size": 1, "sha256": hashlib.sha256(b"z").hexdigest()}])
        cases["file checksum"] = mapk.assemble(man, [b"x"])
        cases["trailing data"] = good + b"\0"
        cases["bad magic"] = b"MAPX" + good[4:]
        cases["oversized manifest"] = pkg({"desc": "x" * 80, "author": "y" * 32,
                                          "pad": "z" * (mapk.MANIFEST_MAX + 16)}, [("main.lua", b"x")])
        for label, data in cases.items():
            with self.assertRaises(mapk.PkgError, msg=label):
                mapk.parse(data)
            if os.path.exists(HELPER):
                ok, out = device_install(data)
                self.assertFalse(ok, "%s accepted by device code: %s" % (label, out))
        if os.path.exists(HELPER):
            self.assertTrue(device_install(good)[0])

    def test_build_rejects_bad_names(self):
        with tempfile.TemporaryDirectory() as d:
            with open(os.path.join(d, "app.json"), "w") as f:
                json.dump({"id": "t.x", "name": "X", "version": "1.0.0", "api": 1}, f)
            with open(os.path.join(d, "main.lua"), "w") as f:
                f.write("x=1")
            with open(os.path.join(d, "Bad.lua"), "w") as f:
                f.write("x=1")
            with self.assertRaises(mapk.PkgError):
                mapk.build(d)


class CatalogTest(unittest.TestCase):
    """G1: catalog format, signature, rollback and the reference server (host, E1)."""

    @classmethod
    def setUpClass(cls):
        import catalog
        from cryptography.hazmat.primitives.asymmetric import ec
        cls.cat = catalog
        cls.key = ec.generate_private_key(ec.SECP256R1())
        cls.other = ec.generate_private_key(ec.SECP256R1())
        cls.tmp = tempfile.TemporaryDirectory()
        cls.www = os.path.join(cls.tmp.name, "www")
        apps = os.path.join(DESK, "apps")
        cls.published = catalog.publish(cls.key, cls.www, 5, [os.path.join(apps, "dino"), os.path.join(apps, "counter")])

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def copy(self):
        import shutil
        d = tempfile.mkdtemp(dir=self.tmp.name)
        shutil.rmtree(d)
        shutil.copytree(self.www, d)
        return d

    def test_valid_catalog_verifies(self):
        c = self.cat.verify_dir(self.www, self.cat.pub_hex(self.key), min_seq=5)
        self.assertEqual([a["id"] for a in c["apps"]], ["desk.dino", "demo.counter"])

    def test_rejections(self):
        C = self.cat
        with self.assertRaises(C.CatalogError, msg="wrong key"):
            C.verify_dir(self.www, C.pub_hex(self.other))
        with self.assertRaises(C.CatalogError, msg="rollback"):
            C.verify_dir(self.www, C.pub_hex(self.key), min_seq=6)
        d = self.copy()  # tampered catalog bytes (still valid JSON)
        raw = open(os.path.join(d, "catalog.json"), "rb").read().replace(b'"seq":5', b'"seq":9')
        open(os.path.join(d, "catalog.json"), "wb").write(raw)
        with self.assertRaises(C.CatalogError, msg="tampered catalog"):
            C.verify_dir(d, C.pub_hex(self.key))
        d = self.copy()  # tampered package
        p = os.path.join(d, self.published["apps"][0]["url"])
        b = bytearray(open(p, "rb").read()); b[-1] ^= 1
        open(p, "wb").write(bytes(b))
        with self.assertRaises(C.CatalogError, msg="tampered package"):
            C.verify_dir(d, C.pub_hex(self.key))
        good = dict(self.published["apps"][0])
        for label, change in [("abs url", {"url": "/etc/x"}), ("parent url", {"url": "../x.mapk"}),
                              ("full url", {"url": "http://evil/x.mapk"}), ("bad sha", {"sha256": "AB" * 32}),
                              ("bad id", {"id": "X"}), ("size 0", {"size": 0}), ("bad version", {"version": "1"})]:
            with self.assertRaises(C.CatalogError, msg=label):
                C.check_catalog({"format": 1, "seq": 1, "apps": [dict(good, **change)]}, 100)
        with self.assertRaises(C.CatalogError, msg="too many apps"):
            C.check_catalog({"format": 1, "seq": 1, "apps": [dict(good, id="a.%03d" % i) for i in range(33)]}, 100)
        with self.assertRaises(C.CatalogError, msg="oversize"):
            C.check_catalog({"format": 1, "seq": 1, "apps": []}, C.CATALOG_MAX + 1)
        with self.assertRaises(C.CatalogError, msg="duplicate id"):
            C.check_catalog({"format": 1, "seq": 1, "apps": [good, good]}, 100)

    def test_reference_server_faults(self):
        import socket
        import threading
        import urllib.request
        import catalog_server as cs

        class Opts:
            delay_ms, truncate, drop, missing = 0, "pkgs/", "drop.me", "catalog.json.sig"
        cs.Handler.opts = Opts
        import functools
        srv = cs.Server(("127.0.0.1", 0), functools.partial(cs.Handler, directory=self.www))
        threading.Thread(target=srv.serve_forever, daemon=True).start()
        base = "http://127.0.0.1:%d/" % srv.server_address[1]
        try:
            raw = urllib.request.urlopen(base + "catalog.json", timeout=5).read()
            self.assertEqual(raw, open(os.path.join(self.www, "catalog.json"), "rb").read())
            with self.assertRaises(urllib.error.HTTPError):
                urllib.request.urlopen(base + "catalog.json.sig", timeout=5)
            r = urllib.request.urlopen(base + self.published["apps"][0]["url"], timeout=5)
            with self.assertRaises(Exception, msg="truncated body must not read as complete"):
                body = r.read()
                self.assertEqual(len(body), self.published["apps"][0]["size"])
            with self.assertRaises((urllib.error.URLError, ConnectionError, socket.error, Exception)):
                urllib.request.urlopen(base + "drop.me", timeout=5).read()
        finally:
            srv.shutdown()
            srv.server_close()


if __name__ == "__main__":
    unittest.main(verbosity=1)
