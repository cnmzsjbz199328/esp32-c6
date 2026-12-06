#!/usr/bin/env python3
"""Phase D7 device checks (E2): no-token 401, wrong-code lockout, lock release,
pairing-code expiry. Never pairs successfully (the real code is only on screen).

  DESK_HOST=192.168.0.104 python Desk/test/d_pair_api_test.py      (~3.5 min)
"""
import os
import sys
import time

sys.path.insert(0, os.path.dirname(__file__))
import api_test as a  # noqa: E402

fails = 0


def check(name, ok, detail=""):
    global fails
    fails += 0 if ok else 1
    print("[%s] %.1f %s %s" % ("PASS" if ok else "FAIL", time.time() - T0, name, detail), flush=True)


def pair(code):
    c, j, _ = a.req("POST", "/api/pair", {"code": code}, token=False)
    return c, j.get("error")


T0 = time.time()


def main():
    global fails
    a.t_auth()  # prints its own [PASS]/[FAIL] lines
    fails += sum(1 for _, ok, _ in a.RESULTS if not ok)
    c, j, _ = a.req("POST", "/api/pair/start", token=False)
    check("pair/start opens a 120 s window", c == 200 and j.get("expires_s") == 120, "%d %s" % (c, j))
    codes = [pair("%06d" % n) for n in (1, 2, 3, 4, 5)]
    check("wrong codes 1-4 -> 403 wrong_code", all(x == (403, "wrong_code") for x in codes[:4]), str(codes))
    check("5th wrong code locks or is refused", codes[4][0] in (403, 429), str(codes[4]))
    check("6th attempt while locked -> 429", pair("000006") == (429, "locked"))
    c, j, _ = a.req("POST", "/api/pair/start", token=False)
    check("pair/start while locked -> 429", c == 429, str(c))
    time.sleep(62)
    c, j, _ = a.req("POST", "/api/pair/start", token=False)
    check("lock released after 60 s; new window opens", c == 200, str(c))
    opened = time.time()
    check("wrong code in new window -> 403", pair("000007") == (403, "wrong_code"))
    time.sleep(max(0, 122 - (time.time() - opened)))
    check("code window expired after 120 s -> 410", pair("000008") == (410, "no_code"))
    print("[d_pair_api] END %s" % ("all checks passed" if not fails else "%d failed" % fails), flush=True)
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
