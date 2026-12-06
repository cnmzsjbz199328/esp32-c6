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
            "api": pkg({"api": 2}, [("main.lua", b"x")]),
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


if __name__ == "__main__":
    unittest.main(verbosity=1)
