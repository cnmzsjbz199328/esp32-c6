#!/usr/bin/env python3
"""H11 local firmware OTA and rollback on the real board (E2).

  DESK_HOST=192.168.0.104 python Desk/test/h_ota_test.py [--image build/DeskOS/DeskOS.ino.bin]

1. garbage and an ESP32-S3 image are refused, no reboot, slot unchanged
2. upload -> reboot into the other slot "pending"; hardware reset (RTS) inside
   the 60 s confirmation window -> bootloader returns to the previous slot
3. upload again, wait past 60 s -> "valid"; RTS reset -> stays on the new slot
4. upload once more so the board ends on the slot it started from, confirmed
Serial logs go to Desk/logs/h11_ota_*.log.
"""
import argparse
import os
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", ".."))
sys.path.insert(0, HERE)
import api_test as a  # noqa: E402

fails = 0


def check(name, ok, detail=""):
    global fails
    fails += 0 if ok else 1
    print("[%s] %s %s" % ("PASS" if ok else "FAIL", name, detail), flush=True)


def fw():
    s = a.status()
    return s.get("ota", {}).get("slot"), s.get("ota", {}).get("state"), s["uptime_s"]


def wait_up(prev_up=None, seconds=60):
    end = time.time() + seconds
    while time.time() < end:
        try:
            c, s, _ = a.req("GET", "/api/status", timeout=3)
            if c == 200 and (prev_up is None or s["uptime_s"] < prev_up):
                return s
        except OSError:
            pass
        time.sleep(1)
    return None


def upload(data):
    c, j, _ = a.req("POST", "/api/firmware", data, timeout=120)
    return c, j


def rts_reset(port, log):
    subprocess.run([sys.executable, os.path.join(ROOT, "SelfTest", "tools", "serial_capture.py"), port, log,
                    "--seconds", "6"], check=True, stdout=subprocess.DEVNULL)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--image", default=os.path.join(ROOT, "build", "DeskOS", "DeskOS.ino.bin"))
    ap.add_argument("--port", default=None)
    args = ap.parse_args()
    port = args.port or "/dev/" + sorted(p for p in os.listdir("/dev") if p.startswith("cu.usbmodem"))[0]
    img = open(args.image, "rb").read()
    stamp = time.strftime("%Y%m%d_%H%M%S")
    log = lambda name: os.path.join(ROOT, "Desk", "logs", "h11_ota_%s_%s.log" % (stamp, name))  # noqa: E731

    slot0, state0, up0 = fw()
    check("start: running slot known", slot0 in ("app0", "app1"), "%s %s" % (slot0, state0))

    # 1) negative images
    c, j = upload(os.urandom(64 * 1024))
    check("garbage image refused", c == 400, "%d %s" % (c, j.get("message")))
    s3 = open(os.path.join(ROOT, "firmware", "examples", "02_button_example.bin"), "rb").read()
    c, j = upload(s3)
    check("ESP32-S3 image refused", c == 400, "%d %s" % (c, j.get("message")))
    slot, state, up = fw()
    check("no reboot, same slot after refusals", slot == slot0 and up >= up0, "%s up %d->%d" % (slot, up0, up))

    # 2) rollback: reset inside the confirmation window
    c, j = upload(img)
    check("upload accepted", c == 200, "%d %s" % (c, j.get("message")))
    s = wait_up(up)
    slot1, state1, up1 = fw()
    check("rebooted into the other slot, pending", slot1 != slot0 and state1 == "pending", "%s %s" % (slot1, state1))
    rts_reset(port, log("rollback_reset"))   # synchronous: the chip has been reset when this returns
    wait_up()
    slot, state, up = fw()
    check("reset before confirmation -> back on the previous slot", slot == slot0, "%s %s" % (slot, state))
    boot = open(log("rollback_reset"), errors="ignore").read()
    check("serial shows the rolled-back slot", "last invalid slot: %s" % slot1 in boot or "rollback" in boot.lower(),
          [l for l in boot.splitlines() if "[OTA]" in l][:3])

    # 3) confirmation survives a reset
    c, j = upload(img)
    check("second upload accepted", c == 200, "%d" % c)
    wait_up(up)
    slot2, state2, up2 = fw()
    time.sleep(max(0, 66 - up2))
    slot, state, up = fw()
    check("confirmed after 60 s healthy", slot == slot2 and state == "valid", "%s %s at %d s" % (slot, state, up))
    rts_reset(port, log("confirmed_reset"))
    wait_up(up)
    slot, state, _ = fw()
    check("confirmed slot survives a reset", slot == slot2 and state == "valid", "%s %s" % (slot, state))

    # 4) back to the starting slot, confirmed
    if slot != slot0:
        before = fw()[2]
        c, j = upload(img)
        check("final upload accepted", c == 200, str(c))
        wait_up(before)
        time.sleep(max(0, 66 - fw()[2]))
        slot, state, _ = fw()
        check("ended on the starting slot, confirmed", slot == slot0 and state == "valid", "%s %s" % (slot, state))
    print("[h11_ota] END %s" % ("all checks passed" if not fails else "%d failed" % fails), flush=True)
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
