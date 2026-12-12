#!/usr/bin/env python3
"""Star Relay USB test peer and fault injector (bounded; E1/E2 only).

The computer has no ESP-NOW radio: this tool talks to DeskOS over USB serial.
The device runs its real co-op session with the "USB test link" (`:coop serial`):
every packet it sends is printed as `[CTX] <dst mac> <hex>`, and this tool
answers with `:crx <src mac> <hex>` lines, which enter the same receive queue
and checks as ESP-NOW packets. Nothing here is evidence of a radio link or of
two-device play (Desk/docs/43_COOP_EVIDENCE.md).

  python3 Desk/tools/coop_peer.py --selftest
      Decodes test/fixtures/coop/golden_v1.txt with this file's own decoder
      (independent of the C++ one) and checks every field and error class.

  ~/.venvs/esp32-c6/bin/python Desk/tools/coop_peer.py --port /dev/cu.usbmodemXXXX run OUTDIR
      E2 scenario against the device (each step bounded by a timeout):
        1 open the co-op screen in USB-test mode, see a DISCOVER broadcast
        2 replay the golden fixture: every negative sample must raise its decode
          counter, no state change
        3 wrong session / wrong peer / version- and config-mismatched invites
          (explicit refusals)
        4 a minimal guest peer (higher MAC: the device hosts): invite, accept,
          clock pings, lobby ready, PREPARE -> READY -> COMMIT, duplicate and
          stale inputs, then silence for 3 s (LINK LOST + pause on the device),
          recovery, BYE (partner left)
        5 stop, status counters, screenshots
      Writes OUTDIR/serial.log, OUTDIR/result.txt, PNG screenshots.
"""
import argparse
import os
import re
import struct
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", ".."))
GOLDEN = os.path.join(ROOT, "Desk", "test", "fixtures", "coop", "golden_v1.txt")

MAGIC = 0x5253
HDR = struct.Struct("<HBBBBHIHHHHI")  # magic major minor type flags len session epoch seq ack rel tick
assert HDR.size == 24
TYPES = {1: "DISCOVER", 2: "INVITE", 3: "INVITE_REPLY", 4: "PING", 5: "PONG", 6: "STATE", 7: "PREPARE",
         8: "READY", 9: "COMMIT", 10: "INPUT", 11: "EVENT", 12: "BYE", 13: "ACK"}
PAYLOAD = {1: 30, 2: 30, 3: 32, 4: 10, 5: 8, 6: 39, 7: 10, 8: 2, 9: 6, 10: 11, 11: 11, 12: 1, 13: 0}
HELLO = struct.Struct("<IHIHI14s")
STATE = struct.Struct("<BBBBBBBBBBBHhIhHHBBIII")
assert HELLO.size == 30 and STATE.size == 39
GAME_ID = 0x52545344


def decode(b):
    """Returns (result, header dict) with the same result names as the C++ decoder."""
    if len(b) < 24:
        return "short", None
    if len(b) > 250:
        return "too_long", None
    f = HDR.unpack_from(b)
    if f[0] != MAGIC:
        return "bad_magic", None
    h = dict(zip(("magic", "major", "minor", "type", "flags", "len", "session", "epoch", "seq", "ack", "rel",
                  "tick"), f))
    if h["major"] != 1:
        return "bad_version", h
    if h["len"] != len(b) - 24:
        return "bad_length", h
    if h["type"] not in TYPES:
        return "unknown_type", h
    if h["len"] < PAYLOAD[h["type"]]:
        return "bad_payload", h
    return "ok", h


def packet(ptype, payload=b"", session=0, epoch=0, seq=0, ack=0, rel=0, tick=0, flags=0, major=1):
    return HDR.pack(MAGIC, major, 0, ptype, flags | (1 if rel else 0), len(payload), session, epoch, seq, ack, rel,
                    tick) + payload


def hello(config_ver, config_hash, nonce=0x5EED, fw=b"usb-peer"):
    return HELLO.pack(GAME_ID, config_ver, config_hash, 3, nonce, fw.ljust(14, b"\0"))


def selftest():
    ok = bad = 0
    expect_names = {"discover", "invite", "invite_reply_accept", "invite_reply_reject_config", "ping", "pong",
                    "state", "prepare", "ready", "commit", "input_catch", "input_jump", "event_bridge", "bye", "ack"}
    seen = set()
    fails = []
    for line in open(GOLDEN):
        if not line.strip() or line.startswith("#"):
            continue
        name, expect, hx = line.split()
        b = bytes.fromhex(hx)
        got, h = decode(b)
        if got != expect:
            fails.append("%s: %s != %s" % (name, got, expect))
            continue
        if got != "ok":
            bad += 1
            continue
        ok += 1
        seen.add(name)
        if (h["epoch"], h["seq"], h["ack"], h["tick"]) != (0x0102, 0xFFFE, 0x0304, 0x89ABCDEF):
            fails.append("%s: header fields %r" % (name, h))
        if name == "state":
            s = STATE.unpack_from(b, 24)
            # phase reason ready level segment first swap cleared clears p0 p1 attempt base start charge next results
            if (s[0], s[8], s[12], s[13], s[16], s[20]) != (4, 5, -2, 0x10203040, 0x9A5B, 0xDEADBEEF):
                fails.append("state payload %r" % (s,))
        if name in ("discover", "invite"):
            g = HELLO.unpack_from(b, 24)
            if g[0] != GAME_ID or g[1] != 1 or g[2] != 0xA1B2C3D4 or g[5].rstrip(b"\0") != b"c6-0.2.0":
                fails.append("hello %r" % (g,))
        if name == "input_catch":
            kind, epoch, iid, tick, arg = struct.unpack_from("<BHHIh", b, 24)
            if (kind, iid, tick, arg) != (6, 4, 6012, -139):
                fails.append("input_catch %r" % ((kind, epoch, iid, tick, arg),))
    if seen != expect_names:
        fails.append("missing samples: %s" % sorted(expect_names - seen))
    if bad < 7:
        fails.append("only %d negative samples" % bad)
    for f in fails:
        print("FAIL", f)
    print("[coop_peer selftest] %d ok samples, %d negative samples, %d failures" % (ok, bad, len(fails)))
    return 0 if not fails else 1


# ---------------------------------------------------------------- device scenario

class Dev:
    def __init__(self, port, outdir):
        sys.path.insert(0, os.path.join(ROOT, "SelfTest", "tools"))
        import serial_screenshot as shot  # opens without resetting the chip
        self.shot = shot
        self.s = shot.open_port(port)
        self.s.timeout = 0.01
        self.outdir = outdir
        self.log = open(os.path.join(outdir, "serial.log"), "ab", buffering=0)
        self.buf = b""
        self.lines = []  # decoded text lines seen so far
        self.ctx = []    # (dst, bytes)

    def pump(self, sec):
        end = time.monotonic() + sec
        while time.monotonic() < end:
            d = self.s.read(4096)
            if not d:
                continue
            self.log.write(d)
            self.buf += d
            while b"\n" in self.buf:
                line, self.buf = self.buf.split(b"\n", 1)
                t = line.decode("latin-1").rstrip("\r")
                self.lines.append(t)
                m = re.match(r"\[CTX\] ([0-9a-f]{12}) ([0-9a-f]+)$", t)
                if m:
                    self.ctx.append((m.group(1), bytes.fromhex(m.group(2))))

    def send(self, text, wait=0.05):
        self.log.write(("[host] %s\n" % text.strip()).encode())
        data = text.encode()
        # The device drains its USB receive buffer (256 B) every few ms: pace long lines.
        for i in range(0, len(data), 64):
            self.s.write(data[i:i + 64])
            if len(data) > 64:
                self.pump(0.008)
        self.pump(wait)

    def crx(self, mac, pkt, wait=0.03):
        self.send(":crx %s %s\n" % (mac, pkt.hex()), wait)

    def wait_line(self, pattern, timeout, start=0):
        end = time.monotonic() + timeout
        rx = re.compile(pattern)
        while True:
            for i in range(start, len(self.lines)):
                if rx.search(self.lines[i]):
                    return self.lines[i]
            if time.monotonic() > end:
                return None
            self.pump(0.05)

    def wait_ctx(self, ptype, timeout, start=0):
        end = time.monotonic() + timeout
        while True:
            for i in range(start, len(self.ctx)):
                r, h = decode(self.ctx[i][1])
                if r == "ok" and h["type"] == ptype:
                    return i, self.ctx[i][0], self.ctx[i][1], h
            if time.monotonic() > end:
                return None
            self.pump(0.05)

    def status(self):
        n = len(self.lines)
        self.send(":coop status\n", 0.3)
        st = {}
        for t in self.lines[n:]:
            for k, v in re.findall(r"(\w+)=(-?\d+)", t):
                st.setdefault(k, int(v))  # first wins: "link_lost" is a flag in the status line, a counter later
            m = re.search(r"phase=(\w+)", t)
            if m:
                st["phase_name"] = m.group(1)
        return st

    def screenshot(self, name):
        self.s.write(b"s")
        buf = b""
        end = time.time() + 4
        hdr = b"[SHOT] 128 128 RGB565LE 32768\n"
        while hdr not in buf and time.time() < end:
            buf += self.s.read(4096)
        if hdr not in buf:
            return False
        pre, data = buf.split(hdr, 1)
        self.log.write(pre)
        while len(data) < 32768 and time.time() < end:
            data += self.s.read(32768 - len(data))
        tail = data[32768:]
        while b"[SHOT] END" not in tail and time.time() < end:
            tail += self.s.read(4096)
        self.log.write(tail)
        px = struct.unpack_from("<16384H", data[:32768])
        rows = []
        for y in range(128):
            row = []
            for x in range(128):
                v = px[y * 128 + x]
                r, g, b = (v >> 11) & 31, (v >> 5) & 63, v & 31
                for _ in range(3):
                    row.extend(((r << 3) | (r >> 2), (g << 2) | (g >> 4), (b << 3) | (b >> 2)))
            for _ in range(3):
                rows.append(row)
        with open(os.path.join(self.outdir, name), "wb") as f:
            f.write(self.shot.png_bytes(384, 384, rows))
        return True


def run(port, outdir):
    os.makedirs(outdir, exist_ok=True)
    d = Dev(port, outdir)
    res = []

    def check(name, ok, detail=""):
        res.append((name, bool(ok), detail))
        print("[%s] %s %s" % ("PASS" if ok else "FAIL", name, detail), flush=True)

    PEER = "fe0000000001"        # higher than any Espressif MAC: the device hosts
    OTHER = "fe0000000002"
    d.pump(0.3)
    d.send(":home\n", 0.3)
    d.send(":coop serial\n", 0.5)
    found = d.wait_ctx(1, 3.0)
    check("device broadcasts DISCOVER on the USB link", found and found[1] == "ffffffffffff")
    if not found:
        return finish(d, res)
    g = HELLO.unpack_from(found[2], 24)
    cfg_ver, cfg_hash, dev_fw = g[1], g[2], g[5].rstrip(b"\0").decode()
    line = d.wait_line(r"\[COOP\] start mode=serial self=([0-9a-f:]{17})", 1.0)
    dev_mac = re.search(r"self=([0-9a-f:]{17})", line).group(1).replace(":", "") if line else ""
    check("device hello", g[0] == GAME_ID and cfg_ver >= 1, "config v%d hash %08x fw %s mac %s" % (cfg_ver, cfg_hash,
                                                                                                    dev_fw, dev_mac))
    d.screenshot("coop_serial_search.png")

    # 2. golden replay: negative samples raise their counters, nothing else changes
    before = d.status()
    expect = {}
    for line in open(GOLDEN):
        if not line.strip() or line.startswith("#"):
            continue
        name, result, hx = line.split()
        if result == "ok":
            continue
        d.crx(PEER, bytes.fromhex(hx), 0.05)
        expect[result] = expect.get(result, 0) + 1
    d.pump(0.3)
    after = d.status()
    keys = {"short": "rx_short", "too_long": "rx_long", "bad_magic": "dec_magic", "bad_version": "dec_version",
            "bad_length": "dec_len", "unknown_type": "dec_type", "bad_payload": "dec_payload"}
    for result, key in keys.items():
        delta = after.get(key, 0) - before.get(key, 0)
        check("golden %s counted" % result, delta == expect.get(result, 0), "%s +%d" % (key, delta))
    check("still searching after malformed input", after.get("phase_name") == "discover", after.get("phase_name"))

    # 3. foreign session / mismatches
    n0 = len(d.ctx)
    d.crx(PEER, packet(4, struct.pack("<IIH", 1, 0, 0), session=0x1234))  # PING outside a session
    bad_cfg = hello(cfg_ver, cfg_hash ^ 1)
    d.crx(PEER, packet(2, bad_cfg, session=0x7777))
    r = d.wait_ctx(3, 2.0, n0)
    rej = r and struct.unpack_from("<BB", r[2], 24)
    check("config-mismatched invite refused", rej and rej[0] == 0 and rej[1] == 4, "reply %r" % (rej,))
    n0 = len(d.ctx)
    d.crx(PEER, packet(2, hello(cfg_ver, cfg_hash), session=0x7778, major=2))
    r = d.wait_ctx(3, 2.0, n0)
    rej = r and struct.unpack_from("<BB", r[2], 24)
    check("protocol-2 invite refused as version", rej and rej[1] == 3, "reply %r" % (rej,))
    st = d.status()
    check("wrong-session packet counted", st.get("wrong_session", 0) >= 1, "wrong_session=%s" % st.get("wrong_session"))

    # 4. minimal guest
    sess = 0x51A2B3C4
    n0 = len(d.ctx)
    d.crx(PEER, packet(1, hello(cfg_ver, cfg_hash)), 0.1)  # be discovered first
    d.crx(PEER, packet(2, hello(cfg_ver, cfg_hash), session=sess), 0.3)
    check("device shows the invitation", d.wait_line(r"\[COOP\] note invite_in", 2.0) is not None)
    d.screenshot("coop_serial_invited.png")
    d.send(":coop accept\n", 0.3)
    r = d.wait_ctx(3, 2.0, n0)
    acc = r and struct.unpack_from("<BB", r[2], 24)
    check("device accepts (reply)", acc and acc[0] == 1, "reply %r" % (acc,))
    seq = [10]
    rel = [0]
    last_rx_rel = [0]
    epoch = [1]
    t0 = time.monotonic()

    def local_ms():
        return int((time.monotonic() - t0) * 1000) & 0xFFFFFFFF

    def snd(ptype, payload=b"", reliable=False):
        seq[0] = (seq[0] + 1) & 0xFFFF
        r_id = 0
        if reliable:
            rel[0] = rel[0] + 1
            r_id = rel[0]
        d.crx(PEER, packet(ptype, payload, session=sess, epoch=epoch[0], seq=seq[0], ack=last_rx_rel[0], rel=r_id,
                           tick=local_ms()), 0.02)
        return r_id

    def drain(start):
        """Acks host reliable packets in order; returns decoded host packets since start."""
        out = []
        for i in range(start, len(d.ctx)):
            res_, h = decode(d.ctx[i][1])
            if res_ != "ok" or h["session"] != sess:
                continue
            out.append((h, d.ctx[i][1]))
            if h["rel"] and h["rel"] == last_rx_rel[0] + 1:
                last_rx_rel[0] = h["rel"]
        return out

    # clock pings until the device answers PONG
    got_pong = False
    for _ in range(10):
        n0 = len(d.ctx)
        snd(4, struct.pack("<IIH", local_ms(), 0, rel[0]))
        if d.wait_ctx(5, 0.3, n0):
            got_pong = True
            break
    check("device answers PING with PONG (host role)", got_pong)
    st = d.status()
    check("device is host in the lobby", st.get("phase_name") == "lobby" and st.get("host") == 1,
          "phase %s host %s" % (st.get("phase_name"), st.get("host")))
    # guest readies (LobbyReady), device readies via key 'd' (A down) after selecting READY (B, B)
    mark = len(d.ctx)
    snd(10, struct.pack("<BHHIh", 3, epoch[0], 0, 0, 1), reliable=True)
    d.pump(0.3)
    d.send("b", 0.15)
    d.send("b", 0.15)
    d.send("d", 0.1)
    d.send("u", 0.1)
    prep = d.wait_ctx(7, 3.0, mark)
    check("both ready -> PREPARE", prep is not None)
    if prep:
        drain(mark)
        run_epoch = struct.unpack_from("<H", prep[2], 24)[0]
        epoch[0] = run_epoch
        mark = len(d.ctx)
        snd(8, struct.pack("<H", run_epoch), reliable=True)  # READY
        com = d.wait_ctx(9, 2.0, mark)
        check("READY -> COMMIT with a future start", com is not None)
        if com:
            ce, start = struct.unpack_from("<HI", com[2], 24)
            check("COMMIT epoch matches PREPARE", ce == run_epoch, "epoch %d start %d" % (ce, start))
        drain(mark)
        # keep the link alive through the countdown and some play
        for _ in range(25):
            snd(4, struct.pack("<IIH", local_ms(), 0, rel[0]))
            d.pump(0.1)
            drain(0)
        d.screenshot("coop_serial_playing.png")
        # duplicate: resend the READY with an old reliable id -> dup_rel; stale epoch input -> stale_epoch
        st0 = d.status()
        seq[0] += 1
        d.crx(PEER, packet(8, struct.pack("<H", run_epoch), session=sess, epoch=epoch[0], seq=seq[0], ack=last_rx_rel[0],
                           rel=rel[0], tick=local_ms()), 0.1)
        snd(10, struct.pack("<BHHIh", 6, (run_epoch - 1) & 0xFFFF, 0, 0, 2), reliable=True)  # stale catch
        d.pump(0.3)
        st1 = d.status()
        check("duplicate reliable packet ignored", st1.get("dup_rel", 0) == st0.get("dup_rel", 0) + 1,
              "dup_rel %s -> %s" % (st0.get("dup_rel"), st1.get("dup_rel")))
        check("stale-epoch input dropped", st1.get("stale_epoch", 0) >= st0.get("stale_epoch", 0) + 1,
              "stale_epoch %s -> %s" % (st0.get("stale_epoch"), st1.get("stale_epoch")))
        # silence: LINK LOST after 2 s, run paused on the device
        n_lines = len(d.lines)
        d.pump(3.0)
        check("silence -> LINK LOST note", d.wait_line(r"\[COOP\] note link_lost", 0.5, n_lines) is not None)
        st = d.status()
        check("device paused, not cleared", st.get("phase_name") == "paused" and st.get("link_lost") == 1,
              "phase %s" % st.get("phase_name"))
        d.screenshot("coop_serial_linklost.png")
        n_lines = len(d.lines)
        for _ in range(5):
            snd(4, struct.pack("<IIH", local_ms(), 0, rel[0]))
            d.pump(0.1)
        check("traffic again -> link back", d.wait_line(r"\[COOP\] note link_back", 1.0, n_lines) is not None)
    # BYE: device returns to "partner left"
    n_lines = len(d.lines)
    for _ in range(3):
        snd(12, bytes([1]))
    check("BYE -> partner left", d.wait_line(r"\[COOP\] note partner_left", 1.0, n_lines) is not None)
    d.screenshot("coop_serial_left.png")
    st = d.status()
    check("no result recorded from the test link", not any("record=duo" in t for t in d.lines))
    d.send(":coop stop\n", 0.5)
    d.send(":home\n", 0.3)
    return finish(d, res)


def finish(d, res):
    passed = sum(1 for _, ok, _ in res if ok)
    with open(os.path.join(d.outdir, "result.txt"), "w") as f:
        for name, ok, detail in res:
            f.write("[%s] %s %s\n" % ("PASS" if ok else "FAIL", name, detail))
        f.write("[COOP-PEER] END passed=%d expected=%d\n" % (passed, len(res)))
    print("[COOP-PEER] END passed=%d expected=%d" % (passed, len(res)))
    return 0 if passed == len(res) else 1


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--selftest", action="store_true")
    ap.add_argument("--port", default="/dev/cu.usbmodem21201")
    ap.add_argument("cmd", nargs="?")
    ap.add_argument("outdir", nargs="?")
    a = ap.parse_args()
    if a.selftest:
        return selftest()
    if a.cmd == "run" and a.outdir:
        return run(a.port, a.outdir)
    ap.print_help()
    return 2


if __name__ == "__main__":
    sys.exit(main())
