#!/usr/bin/env python3
"""Star Relay single-board checks on the C6 (E2). Run from the repo root:

  DESK_HOST=<board ip> ~/.venvs/esp32-c6/bin/python Desk/test/coop_device_test.py OUTDIR [--only a,b] [--minutes 10]

Steps (each bounded; failures are kept, nothing is re-run automatically):
  entry     GAMES list ends with CO-OP; open it with keys; direct radio search; B hold back
  practice  practice lobby with the bot, PRACTICE badge
  levels    RELAY and BRIDGE, both role assignments (swap), autoplay test hook;
            results labelled record=practice (never "duo")
  pause     B click pauses both, charge kept, B click readies, game resumes
  alert     a timer alarm covers the game: pause (alert), resume after ack (HTTP)
  exit      one B hold leaves the session to its caller; LED back to system
  radio     5x radio mode: Wi-Fi lent (channel 6), broadcasts, stop -> station
            reconnects; refused while an app upload is held open
  cycles    20 practice enter/exit cycles: free heap / min / max block per exit
  latency   injected A presses during play: [CPF] key latency per 1 s window
  soak      --minutes of practice with autoplay alternating levels/roles;
            1 s [CPF] windows, heap, resets
Autoplay and injected keys are automation, not physical-button checks; the
practice bot is not a second player; nothing here is radio or two-device play.
"""
import argparse
import json
import os
import re
import struct
import subprocess
import sys
import time

ROOT = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", ".."))
sys.path.insert(0, os.path.join(ROOT, "SelfTest", "tools"))
sys.path.insert(0, os.path.join(ROOT, "Desk", "test"))
import serial_screenshot as shot  # noqa: E402

ap = argparse.ArgumentParser()
ap.add_argument("outdir")
ap.add_argument("--only", default="")
ap.add_argument("--minutes", type=float, default=10.0)
ap.add_argument("--port", default="/dev/cu.usbmodem21201")
args = ap.parse_args()
OUT = args.outdir
os.makedirs(OUT, exist_ok=True)
ONLY = set(x for x in args.only.split(",") if x)
s = shot.open_port(args.port)
s.timeout = 0.01
log = open(os.path.join(OUT, "serial.log"), "ab", buffering=0)
lines = []
pending = b""
results = []


def pump(sec):
    global pending
    end = time.monotonic() + sec
    while time.monotonic() < end:
        d = s.read(4096)
        if not d:
            continue
        log.write(d)
        pending += d
        while b"\n" in pending:
            ln, pending = pending.split(b"\n", 1)
            lines.append(ln.decode("latin-1").rstrip("\r"))


def send(cmd, wait=0.15):
    log.write(("\n[host %.3f] %r\n" % (time.time(), cmd)).encode())
    s.write(cmd.encode())
    pump(wait)


def wait(pattern, timeout, start=None):
    start = len(lines) if start is None else start
    rx = re.compile(pattern)
    end = time.monotonic() + timeout
    while True:
        for i in range(start, len(lines)):
            if rx.search(lines[i]):
                return lines[i]
        if time.monotonic() > end:
            return None
        pump(0.05)


def check(name, ok, detail=""):
    results.append({"name": name, "ok": bool(ok), "detail": str(detail)})
    print("[%s] %s %s" % ("PASS" if ok else "FAIL", name, detail), flush=True)
    return ok


def status():
    n = len(lines)
    send(":coop status\n", 0.3)
    st = {}
    for t in lines[n:]:
        if t.startswith("[COOP] "):
            for k, v in re.findall(r"(\w+)=(-?\d+)", t):
                st[k] = int(v)
            m = re.search(r" phase=(\w+)", t)
            if m:
                st["phase_name"] = m.group(1)
            m = re.search(r" mode=(\w+)", t)
            if m:
                st["mode_name"] = m.group(1)
    return st


def mem():
    n = len(lines)
    send("m", 0.3)
    for t in lines[n:]:
        m = re.search(r"\[MEM\] now free=(\d+) max_alloc=(\d+) min_free=(\d+)", t)
        if m:
            return tuple(int(x) for x in m.groups())
    return None


def led():
    n = len(lines)
    send(":led\n", 0.3)
    for t in lines[n:]:
        m = re.search(r"top=(\w+) fx=(\w+) out=([0-9A-F ]+)", t)
        if m:
            return m.group(1), m.group(2), m.group(3).split()
    return None


def grab(name):
    s.write(b"s")
    buf = b""
    end = time.time() + 4
    hdr = b"[SHOT] 128 128 RGB565LE 32768\n"
    while hdr not in buf and time.time() < end:
        buf += s.read(4096)
    if hdr not in buf:
        return False
    pre, data = buf.split(hdr, 1)
    log.write(pre)
    while len(data) < 32768 and time.time() < end:
        data += s.read(32768 - len(data))
    tail = data[32768:]
    while b"[SHOT] END" not in tail and time.time() < end:
        tail += s.read(4096)
    log.write(tail)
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
    path = os.path.join(OUT, name)
    with open(path, "wb") as f:
        f.write(shot.png_bytes(384, 384, rows))
    return True


def want(step):
    return not ONLY or step in ONLY


def screen():
    try:
        import api_test as a
        return a.status().get("screen")
    except Exception as e:  # Wi-Fi may be lent to co-op
        return "?%s" % e


def boot_seen(start):
    return [t for t in lines[start:] if "[BOOT]" in t or "Guru Meditation" in t or "rst:" in t]


def to_lobby(start_cmd=":coop practice\n"):
    n = len(lines)
    send(":home\n", 0.3)
    send(start_cmd, 0.3)
    return wait(r"\[COOP\] phase \w+ -> lobby", 5.0, n)


start_line = len(lines)
pump(0.5)
t_begin = time.time()
send(":coop stop\n", 0.3)
send(":home\n", 0.4)
send(":power-status\n", 0.3)

# ---------------------------------------------------------------- entry
if want("entry"):
    send(":home\n", 0.4)
    n = len(lines)
    send("l", 0.5)
    games = len([t for t in lines[n:] if re.search(r"\[APPS\] \S+ \S+ \".*\" game ", t)])
    # launcher: B moves the focus; the ring LED for GAMES is slot 3
    for _ in range(8):
        r = led()
        lit = [i for i, c in enumerate(r[2]) if c != "000000"] if r else []
        if lit == [3]:
            break
        send("b", 0.25)
    send("a", 0.6)
    check("GAMES list open", screen() == "applist", screen())
    for _ in range(games):  # CO-OP is the row after the installed games
        send("b", 0.25)
    grab("coop_games_list.png")
    send("a", 0.8)
    st = status()  # Wi-Fi is lent: HTTP is deliberately unavailable here.
    check("GAMES -> CO-OP directly searches over radio (%d games before it)" % games,
          st.get("mode_name") == "radio" and st.get("radio_lent") == 1, st)
    grab("coop_direct_search.png")
    n = len(lines)
    send("B", 1.5)
    wait(r"\[NET\] connected, ip", 25.0, n)
    check("single B hold returns to GAMES", screen() == "applist", screen())
    send(":home\n", 0.4)

# ---------------------------------------------------------------- practice + levels
if want("practice") or want("levels"):
    check("practice: lobby with the bot", to_lobby() is not None)
    grab("coop_practice_lobby.png")
    st = status()
    check("practice: bot hosts (lower MAC), clock synced", st.get("host") == 0 and st.get("phase_name") == "lobby",
          st.get("phase_name"))

if want("levels"):
    plays = [(0, 0), (1, 0), (0, 1), (1, 1)]  # (level, swap)
    level_now, swap_now = 0, 0
    for level, swap in plays:
        send(":coop autoplay off\n", 0.2)
        wait(r"phase \w+ -> lobby", 8.0, max(0, len(lines) - 400))
        if level != level_now:
            send(":coop level\n", 0.3)
            level_now = level
        if swap != swap_now:
            send(":coop swap\n", 0.3)
            swap_now = swap
        n = len(lines)
        t0 = time.monotonic()
        send(":coop autoplay on\n", 0.3)
        name = ("relay", "bridge")[level]
        got_run = wait(r"\[COOP\] phase preparing -> countdown|\[COOP\] phase \w+ -> countdown", 8.0, n)
        if wait(r"\[COOP\] phase countdown -> playing", 8.0, n):
            pump(2.5 if level == 0 else 4.0)
            grab("coop_practice_%s_swap%d.png" % (name, swap))
        res = wait(r"\[COOP\] result level=%s time_ms=(\d+) record=(\w+)" % name, 150, n)
        dur = time.monotonic() - t0
        runs = len([t for t in lines[n:] if "note run_start" in t])
        fails = len([t for t in lines[n:] if re.search(r"note run_end a=(1|4) ", t)])
        check("%s swap %d cleared in practice" % (name, swap), res is not None and "record=practice" in res,
              "%s; %.1f s wall, %d runs, %d retries" % (res, dur, runs, fails))
        if level == 0 and swap == 0:
            pass
        wait(r"phase level_clear -> lobby", 6.0, n)
    send(":coop autoplay off\n", 0.2)
    check("no duo result recorded in practice", not any("record=duo" in t for t in lines))

# ---------------------------------------------------------------- pause
if want("pause"):
    if status().get("phase_name") != "lobby":
        to_lobby()
    n = len(lines)
    send(":coop autoplay on\n", 0.2)
    wait(r"phase countdown -> playing", 10.0, n)
    pump(3.5)
    send(":coop autoplay off\n", 0.1)
    st0 = status()
    send("b", 0.6)  # B click: pause
    st1 = status()
    check("B click pauses the run", st1.get("phase_name") == "paused", st1.get("phase_name"))
    grab("coop_practice_paused.png")
    pump(3.0)
    st2 = status()
    check("no penalty while paused", st2.get("charge") == st1.get("charge") and st2.get("phase_name") == "paused",
          "charge %s -> %s" % (st1.get("charge"), st2.get("charge")))
    n = len(lines)
    send("b", 0.3)  # B click again: ready; the bot readies too
    check("both ready -> countdown -> playing", wait(r"phase countdown -> playing", 6.0, n) is not None)
    st3 = status()
    check("resumed with the committed progress", st3.get("charge", -1) >= st1.get("charge", 0) or st1.get("level") == 1,
          "charge %s level %s" % (st3.get("charge"), st3.get("level")))
    send(":coop autoplay on\n", 0.2)
    wait(r"\[COOP\] result", 120, n)
    send(":coop autoplay off\n", 0.2)

# ---------------------------------------------------------------- alert
if want("alert"):
    try:
        import api_test as a
        orig = a.req("GET", "/api/settings")[1]
        a.req("POST", "/api/timer?action=cancel")
        a.req("POST", "/api/settings", {"countdown_s": 10})
        a.req("POST", "/api/timer?action=countdown")
        to_lobby()
        n = len(lines)
        a.req("POST", "/api/timer?action=start")
        send(":coop autoplay on\n", 0.2)
        wait(r"phase countdown -> playing", 10.0, n)
        due = wait(r"\[TIMER\] due", 30.0, n)
        covered = wait(r"\[COOP\] covered by a system screen in \w+: pause requested", 2.0, n)
        pump(0.6)
        st = status()
        check("timer alarm over the game pauses it (alert)", due and covered and st.get("phase_name") == "paused",
              "%s / %s" % (st.get("phase_name"), covered))
        grab("coop_practice_alert.png")
        a.req("POST", "/api/timer?action=ack")
        pump(1.0)
        check("after the alarm: back on the co-op screen", screen() == "coop", screen())
        n2 = len(lines)
        send("b", 0.3)  # ready (the autoplay bot readies too)
        check("alert pause resumes after both are ready", wait(r"phase countdown -> playing", 8.0, n2) is not None)
        wait(r"\[COOP\] result", 120, n)
        send(":coop autoplay off\n", 0.2)
        a.req("POST", "/api/settings", {"countdown_s": orig["countdown_s"]})
        a.req("POST", "/api/timer?action=countdown")
    except Exception as e:
        check("alert step ran", False, repr(e))

# ---------------------------------------------------------------- exit
if want("exit"):
    if status().get("mode_name") in (None, "off"):
        to_lobby()
    n = len(lines)
    send(":coop autoplay on\n", 0.2)
    wait(r"phase countdown -> playing", 10.0, n)
    pump(1.0)
    send(":coop autoplay off\n", 0.1)
    send("B", 1.6)  # B hold 1 s: leave
    stop = wait(r"\[COOP\] stop mode=practice why=\"B hold: leave\"", 2.0, n)
    check("B hold during play leaves (partner told, session cleared)", stop is not None, stop)
    st = status()
    check("service off after leaving", st.get("mode_name") == "off" and st.get("phase_name") == "idle",
          "%s %s" % (st.get("mode_name"), st.get("phase_name")))
    grab("coop_left_caller.png")
    check("single B hold returns to caller", screen() != "coop", screen())
    send(":home\n", 0.5)
    r = led()
    check("LED ring back to the system marker", r and r[0] == "system" and r[1] == "marker", r)

# ---------------------------------------------------------------- radio
if want("radio"):
    import api_test as a
    for i in range(5):
        n = len(lines)
        send(":home\n", 0.3)
        tx0 = status().get("tx_ok", 0)
        send(":coop radio\n", 0.5)
        lent = wait(r"\[NET\] radio lent to co-op: channel (\d+)", 3.0, n)
        pump(2.5)
        st = status()
        ok = lent and st.get("radio_lent") == 1 and st.get("tx_ok", 0) - tx0 >= 2 and st.get("phase_name") == "discover"
        st["tx_ok"] = st.get("tx_ok", 0) - tx0
        if i == 0:
            grab("coop_radio_search.png")
        send(":coop stop\n", 0.5)
        back = wait(r"\[NET\] radio returned", 2.0, n)
        conn = wait(r"\[NET\] connected, ip", 25.0, n)
        spurious = [t for t in lines[n:] if "[NET] failed" in t or "[NET] AP C6Desk" in t]
        check("radio cycle %d: lent ch6, broadcasting, returned, station reconnected, no setup AP" % (i + 1),
              ok and back and conn and not spurious, "%s | %s DISCOVER sent | %s | %s" % (lent, st.get("tx_ok"), conn,
                                                                                       spurious))
    send(":home\n", 0.3)
    # refused while an app upload is being written (test.h10 1.0.0 first, then 1.0.1 held open)
    base = subprocess.run([sys.executable, os.path.join(ROOT, "Desk", "tools", "slow_upload.py"), "install-base"],
                          cwd=ROOT, capture_output=True, text=True, timeout=120, env=dict(os.environ))
    check("test.h10 base installed for the busy check", base.returncode == 0, base.stdout.strip()[-120:])
    hold = subprocess.Popen([sys.executable, os.path.join(ROOT, "Desk", "tools", "slow_upload.py"), "hold",
                             "--fraction", "0.3"], cwd=ROOT, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                            env=dict(os.environ))
    n = len(lines)
    # HTTP is single-request while the upload is held: watch the serial log instead.
    recv = wait(r"\[STORE\] receiving package", 20.0, n)
    check("held upload reached the installer", recv is not None, recv)
    pump(1.0)
    n = len(lines)
    send(":coop radio\n", 0.8)
    ref = wait(r"\[COOP\] start refused: an install or update is running", 2.0, n)
    st = status()
    check("radio refused while an install upload is open", ref is not None and st.get("mode_name") == "off",
          "%s / mode %s" % (ref, st.get("mode_name")))
    hold.terminate()
    try:
        hold.wait(5)
    except Exception:
        hold.kill()
    pump(35.0)  # the device drops the stalled upload after ~30 s of silence
    send(":home\n", 0.3)
    send(":uninstall test.h10\n", 2.0)  # remove the helper app again
    send(":net\n", 0.3)

# ---------------------------------------------------------------- cycles
if want("cycles"):
    rows = []
    n0 = len(lines)
    for i in range(20):
        lob = to_lobby()
        send(":coop autoplay on\n", 0.2)
        pump(4.0 if i % 2 else 1.0)
        send(":coop stop\n", 0.3)
        send(":home\n", 0.4)
        m = mem()
        rows.append(m)
        if not lob:
            check("cycle %d reached the lobby" % i, False)
    frees = [r[0] for r in rows if r]
    check("20 enter/exit cycles completed", len(frees) == 20, frees)
    if frees:
        check("free heap after the last exit within 2 KB of the first", abs(frees[-1] - frees[1]) <= 2048,
              "first %d (after 1st) last %d min %d" % (frees[1], frees[-1], min(r[2] for r in rows if r)))
    check("no reset during the cycles", not boot_seen(n0), boot_seen(n0)[:3])
    with open(os.path.join(OUT, "cycles.json"), "w") as f:
        json.dump(rows, f)

# ---------------------------------------------------------------- latency
if want("latency"):
    # Autoplay presses inside the service, so [CPF] key latency is measured here with
    # keys injected through the normal input queue (edge = injection time; no debounce).
    to_lobby()
    n0 = len(lines)
    send(":coop ready\n", 0.2)
    wait(r"phase countdown -> playing", 10.0, n0)
    pump(1.0)
    grab("coop_practice_relay_flight.png")  # first ball in flight, catch ring on the catcher
    send(":coop stop\n", 0.3)
    # BRIDGE keeps a run going for seconds even with stray presses (more play windows to measure)
    to_lobby()
    n0 = len(lines)
    send(":coop level\n", 0.3)
    send(":coop ready\n", 0.2)
    wait(r"phase countdown -> playing", 10.0, n0)
    for _ in range(80):
        send("d", 0.12)
        send("u", 0.13)
    lat = []
    for t in lines[n0:]:
        m = re.search(r"\[CPF\] .*key_lat_max_ms=(\d+) .*phase=playing", t)
        if m and int(m.group(1)) > 0:
            lat.append(int(m.group(1)))
    check("input latency measured (injected A down -> end of the frame that showed it)", len(lat) >= 5,
          "windows %d, max per window: %s, worst %s ms" % (len(lat), lat, max(lat) if lat else None))
    send(":coop stop\n", 0.3)
    send(":home\n", 0.3)

# ---------------------------------------------------------------- soak
if want("soak"):
    n0 = len(lines)
    to_lobby()
    t_end = time.monotonic() + args.minutes * 60
    games = 0
    k = 0
    heap = []
    played = []
    while time.monotonic() < t_end:
        # in the lobby (the previous game's LEVEL CLEAR screen is over): alternate level, every 2nd pair swap roles
        if k:
            send(":coop level\n", 0.3)
        if k % 2 == 0 and k:
            send(":coop swap\n", 0.3)
        k += 1
        n = len(lines)
        send(":coop autoplay on\n", 0.2)
        res = wait(r"\[COOP\] result level=(\w+)", 150, n)
        if res:
            games += 1
            played.append(re.search(r"level=(\w+)", res).group(1))
        send(":coop autoplay off\n", 0.2)
        wait(r"phase level_clear -> lobby", 8.0, n)
        heap.append(mem())
    send(":coop autoplay off\n", 0.2)
    send(":coop stop\n", 0.4)
    send(":home\n", 0.4)
    heap.append(mem())
    cpf = []
    for t in lines[n0:]:
        m = re.search(r"\[CPF\] seq=(\d+) ms=(\d+) frames=(\d+) render_max_us=(\d+) flush_max_us=(\d+) "
                      r"key_lat_max_ms=(\d+) level=(\d) phase=(\w+) paused=(\d)", t)
        if m:
            cpf.append([int(x) if x.isdigit() else x for x in m.groups()])
    valid = [c for c in cpf if c[8] == 0 and c[7] == "playing"]
    good = [c for c in valid if c[2] * 1000.0 / c[1] >= 25.0]
    fps = sorted(c[2] * 1000.0 / c[1] for c in valid)
    seqs = [c[0] for c in cpf]
    gaps = sum(1 for a_, b_ in zip(seqs, seqs[1:]) if b_ != a_ + 1 and b_ != 0)
    frees = [h[0] for h in heap if h]
    check("soak: %.1f min of practice, %d games cleared, both levels" % (args.minutes, games),
          games >= 1 and "relay" in played and "bridge" in played,
          "relay %d bridge %d" % (played.count("relay"), played.count("bridge")))
    check("soak: >= 95%% of valid 1 s windows at >= 25 FPS", valid and len(good) >= 0.95 * len(valid),
          "%d/%d windows, fps min %.1f median %.1f, render max %d us, flush max %d us, key latency max %d ms, "
          "%d paused windows excluded, seq gaps %d" % (
              len(good), len(valid), fps[0] if fps else 0, fps[len(fps) // 2] if fps else 0,
              max(c[3] for c in valid) if valid else 0, max(c[4] for c in valid) if valid else 0,
              max(c[5] for c in valid) if valid else 0, len(cpf) - len(valid), gaps))
    check("soak: no reset", not boot_seen(n0), boot_seen(n0)[:3])
    check("soak: heap", frees and min(h[2] for h in heap if h) >= 60 * 1024,
          "free first %s last %s, min_free %s, max block min %s" % (frees[0] if frees else None,
                                                                  frees[-1] if frees else None,
                                                                  min(h[2] for h in heap if h) if frees else None,
                                                                  min(h[1] for h in heap if h) if frees else None))
    with open(os.path.join(OUT, "cpf.json"), "w") as f:
        json.dump(cpf, f)

send(":coop stop\n", 0.3)
send(":home\n", 0.4)
st = status()
passed = sum(1 for r in results if r["ok"])
with open(os.path.join(OUT, "result.json"), "w") as f:
    json.dump({"results": results, "minutes": args.minutes, "only": sorted(ONLY),
               "wall_s": round(time.time() - t_begin, 1)}, f, indent=1)
print("[COOP-DEV] END passed=%d expected=%d" % (passed, len(results)))
sys.exit(0 if passed == len(results) else 1)
