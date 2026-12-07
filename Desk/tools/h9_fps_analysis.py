#!/usr/bin/env python3
"""Classify and score the [PERF] windows of an E3 run's serial log (log replay, E1).

  python3 Desk/tools/h9_fps_analysis.py Desk/logs/h9_e3_<stamp> [--out FILE]
  python3 Desk/tools/h9_fps_analysis.py --selftest

`e3_run.py` imports score() for criteria 11 and 12 (05_TESTING.md, v2).

Alignment: the serial log has no host timestamps, so every [PERF] window is
matched to the event lines between the previous window of the same app run
(or its [RT] start line) and the window's own line. Categories for windows
below 25 FPS:
  (a) alarm   - the timer alarm overlay paused the app inside the window
                ([TIMER] due / action=ack in the window, or an alarm still
                pending at its start). Design behaviour: no frames while paused.
  (b) install - a package upload/install/uninstall ([STORE] ...) inside it (R-A6).
  (c) nvs     - another timer command or a [TIMER] checkpoint line inside it
                (the periodic 60 s checkpoint itself has no log line; due/ack
                also write NVS and are counted under (a)).
  (d) edge    - first window after [RT] start, or window_ms < 4500.
  (e) other.

Alarm episodes: the windows from the one open at `due` to the one containing
`ack` (same app run) are pooled, and their frame rate over the time the app
was NOT paused is frames * 1000 / (sum(window_ms) - (ack - due)), using the
device's monotonic microsecond stamps of the two [TIMER] lines.
"""
import argparse
import os
import re
import sys

LOW = 25.0


def parse(text):
    """Return (windows, episodes, pf_gaps) from serial log text."""
    windows, episodes, pf_gaps = [], [], []
    events = []
    run = 0                 # increments at every [RT] start
    run_start_line = 0
    prev_end_line = 0       # line of the previous window in this run (or the [RT] start)
    first_after_start = False
    cur_ep = None
    pf_prev = None
    for ln, l in enumerate(text.splitlines(), 1):
        m = re.match(r"\[PF\] (\d+) ", l)
        if m:
            n = int(m.group(1))
            if pf_prev is not None and n != pf_prev + 1:
                pf_gaps.append({"line": ln, "from": pf_prev, "to": n, "missing": max(0, n - pf_prev - 1)})
            pf_prev = n
            continue
        m = re.match(r"\[RT\] start (\S+)", l)
        if m:
            run += 1
            run_start_line = prev_end_line = ln
            events, first_after_start = [], True
            continue
        if l.startswith("[RT] stop"):
            events = []
            continue
        m = re.match(r"\[TIMER\] due mono_us=(\d+)", l)
        if m:
            events.append("due")
            cur_ep = {"due_us": int(m.group(1)), "ack_us": None, "due_line": ln, "ack_line": None,
                      "run": run, "windows": []}
            episodes.append(cur_ep)
            continue
        m = re.match(r"\[TIMER\] action=ack mono_us=(\d+)", l)
        if m:
            events.append("ack")
            if cur_ep is not None and cur_ep["ack_us"] is None:
                cur_ep["ack_us"], cur_ep["ack_line"] = int(m.group(1)), ln
            continue
        if l.startswith("[TIMER] action=") or l.startswith("[TIMER] checkpoint"):
            events.append("nvs")
            continue
        if l.startswith("[STORE] "):
            events.append("install")
            continue
        m = re.match(r"\[PERF\] (\S+) fps=([\d.]+) .*frames=(\d+) window_ms=(\d+)", l)
        if m:
            windows.append({"idx": len(windows), "line": ln, "start_line": prev_end_line, "run": run,
                            "app": m.group(1), "fps": float(m.group(2)), "frames": int(m.group(3)),
                            "window_ms": int(m.group(4)), "events": events, "first": first_after_start,
                            "alarm_at_start": False, "episode": None})
            prev_end_line = ln
            events, first_after_start = [], False
    pending = False
    for w in windows:
        w["alarm_at_start"] = pending
        for e in w["events"]:
            pending = True if e == "due" else False if e == "ack" else pending
    for k, ep in enumerate(episodes):
        ack_l = ep["ack_line"] if ep["ack_line"] is not None else float("inf")
        for w in windows:
            # window covers (start_line, line]; it overlaps the pause if it ends after
            # `due` and starts before `ack`, inside the app run that was paused
            if w["run"] == ep["run"] and w["line"] > ep["due_line"] and w["start_line"] < ack_l \
                    and w["episode"] is None:
                w["episode"] = k
                ep["windows"].append(w["idx"])
    for w in windows:
        ev = set(w["events"])
        if w["episode"] is not None or "due" in ev or "ack" in ev or w["alarm_at_start"]:
            w["cat"] = "a"
        elif "install" in ev:
            w["cat"] = "b"
        elif "nvs" in ev:
            w["cat"] = "c"
        elif w["first"] or w["window_ms"] < 4500:
            w["cat"] = "d"
        else:
            w["cat"] = "e"
    for ep in episodes:
        ws = [windows[i] for i in ep["windows"]]
        ep["pause_ms"] = (ep["ack_us"] - ep["due_us"]) / 1000.0 if ep["ack_us"] is not None else None
        span = sum(w["window_ms"] for w in ws)
        if ws and ep["pause_ms"] is not None and span - ep["pause_ms"] > 0:
            ep["run_fps"] = sum(w["frames"] for w in ws) * 1000.0 / (span - ep["pause_ms"])
        else:
            ep["run_fps"] = None   # incomplete episode: its windows are scored raw
    return windows, episodes, pf_gaps


def score(text, low=LOW):
    """Criteria 11 (v1 raw and v2 pause-adjusted) and 12 (capture complete)."""
    windows, episodes, gaps = parse(text)
    n = len(windows)
    pf = re.findall(r"^\[PF\] (\d+) (\d+) (\d+)(?: |$)", text, re.M)
    paired = len(pf) == n and n > 0 and all(
        int(p[1]) == w["frames"] and int(p[2]) == w["window_ms"]
        for p, w in zip(pf, windows))
    raw_ok = sum(w["fps"] >= low for w in windows)
    v2_ok = 0
    v2_min = None
    for w in windows:
        ep = episodes[w["episode"]] if w["episode"] is not None else None
        f = ep["run_fps"] if ep is not None and ep["run_fps"] is not None else w["fps"]
        v2_ok += f >= low
        v2_min = f if v2_min is None else min(v2_min, f)
    missing = sum(g["missing"] for g in gaps) + sum(1 for g in gaps if g["missing"] == 0)
    return {"windows": n, "raw_ok": raw_ok, "raw_min": min((w["fps"] for w in windows), default=0.0),
            "v2_ok": v2_ok, "v2_min": v2_min if v2_min is not None else 0.0,
            "episodes": len(episodes), "episodes_adjusted": sum(1 for e in episodes if e["run_fps"] is not None),
            "pf_gaps": gaps, "pf_missing": missing,
            "v2_pass": n > 0 and v2_ok >= 0.95 * n, "capture_complete": paired and not gaps, "pf_paired": paired}


def report(run_dir):
    text = open(os.path.join(run_dir, "serial.log"), errors="ignore").read()
    windows, episodes, gaps = parse(text)
    sc = score(text)
    names = {"a": "(a) alarm overlay paused the app", "b": "(b) install/upload during play",
             "c": "(c) timer NVS write, no alarm", "d": "(d) start/exit edge window", "e": "(e) other"}
    out = []
    p = out.append
    total = len(windows)
    low = [w for w in windows if w["fps"] < LOW]
    p("# E3 FPS window analysis (log replay, E1) - Desk/tools/h9_fps_analysis.py")
    p("run: %s" % os.path.normpath(run_dir))
    p("windows: %d  >= %.0f FPS: %d (%.2f%%)  below: %d  min %.1f" % (
        total, LOW, total - len(low), 100.0 * (total - len(low)) / total if total else 0, len(low),
        sc["raw_min"]))
    for g in gaps:
        p("serial capture gap: [PF] sequence %d -> %d at serial.log:%d (%d windows produced by the device"
          " are missing from the log)" % (g["from"], g["to"], g["line"], g["missing"]))
    p("")
    p("## Windows below %.0f FPS by category" % LOW)
    p("%-34s %6s %6s %8s  %s" % ("category", "low", "all", "min FPS",
                                 "examples (serial.log line: app fps frames/window_ms)"))
    for c in "abcde":
        ws = [w for w in windows if w["cat"] == c]
        lw = [w for w in ws if w["fps"] < LOW]
        ex = ", ".join("%d: %s %.1f %d/%d" % (w["line"], w["app"].replace("desk.", ""), w["fps"], w["frames"],
                                              w["window_ms"]) for w in lw[:3])
        p("%-34s %6d %6d %8s  %s" % (names[c], len(lw), len(ws), "%.1f" % min(w["fps"] for w in lw) if lw else "-",
                                     ex))
    p("")
    p("## Alarm episodes: frame rate while the app was not paused")
    done = [e for e in episodes if e["run_fps"] is not None]
    if done:
        rf = sorted(e["run_fps"] for e in done)
        p("episodes: %d (%d with windows)  paused due->ack %.0f-%.0f ms  running-time FPS min %.1f median %.1f "
          "max %.1f; below %.0f: %d" % (len(episodes), len(done), min(e["pause_ms"] for e in done),
                                        max(e["pause_ms"] for e in done), rf[0], rf[len(rf) // 2], rf[-1], LOW,
                                        sum(1 for r in rf if r < LOW)))
    for i, ep in enumerate(episodes, 1):
        if ep["run_fps"] is None:
            p("  ep%02d due@serial.log:%d incomplete or no game window (scored raw)" % (i, ep["due_line"]))
        else:
            p("  ep%02d due@serial.log:%d pause %.0f ms windows %s -> running-time %.1f FPS" % (
                i, ep["due_line"], ep["pause_ms"], "/".join("%.1f" % windows[k]["fps"] for k in ep["windows"]),
                ep["run_fps"]))
    p("")
    p("## Criterion 11 under v1 (raw) and v2 (alarm windows scored on running time); internal capture checks")
    p("v1 raw: %d/%d (%.2f%%) >= %.0f FPS, min %.1f" % (sc["raw_ok"], total, 100.0 * sc["raw_ok"] / total if total
                                                         else 0, LOW, sc["raw_min"]))
    p("v2 adjusted: %d/%d (%.2f%%), min %.1f -> %s" % (sc["v2_ok"], total, 100.0 * sc["v2_ok"] / total if total
                                                         else 0, sc["v2_min"], "pass" if sc["v2_pass"] else "fail"))
    p("Internal PF/PERF pairing and continuity only: %s (%d internal windows missing); formal criterion 12 also requires per-round start/stop coverage in e3_run.py" % ("yes" if sc["capture_complete"] else "no", sc["pf_missing"]))
    inst = [w for w in windows if w["cat"] == "b"]
    if inst:
        p("install windows (b): %d, min %.1f, mean %.1f FPS" % (len(inst), min(w["fps"] for w in inst),
                                                            sum(w["fps"] for w in inst) / len(inst)))
    return "\n".join(out) + "\n"


def selftest():
    def perf(app, fps, frames, ms):
        return "[PERF] %s fps=%s update avg=1 frames=%d window_ms=%d" % (app, fps, frames, ms)
    # 1) alarm pause fully explains the low window -> v2 pass, raw fail
    log = "\n".join([
        "[RT] start desk.dino 1.0.0: ok", "[PF] 1 140 5000", perf("desk.dino", 28.0, 140, 5000),
        "[TIMER] due mono_us=10000000 phase=countdown", "[PF] 2 140 5000", perf("desk.dino", 28.0, 140, 5000),
        "[TIMER] action=ack mono_us=14700000 left_us=1", "[PF] 3 9 5000", perf("desk.dino", 1.8, 9, 5000),
        "[RT] stop desk.dino (x)",
        "[RT] start desk.plane 1.0.0: ok", "[PF] 4 145 5000", perf("desk.plane", 29.0, 145, 5000),
    ])
    s = score(log)
    assert s["windows"] == 4 and s["raw_ok"] == 3 and s["v2_ok"] == 4, s
    assert s["capture_complete"] and s["episodes_adjusted"] == 1, s
    w, e, _ = parse(log)
    assert e[0]["windows"] == [1, 2], e      # the plane window after the stop is not pooled
    assert w[3]["episode"] is None and w[3]["cat"] == "d"
    # 2) a real stall during the alarm still fails: 9 frames in 300 ms of running time is fine,
    #    but 3 frames over ~5 s of running time is not
    log2 = log.replace("[PF] 2 140 5000\n" + perf("desk.dino", 28.0, 140, 5000),
                       "[PF] 2 3 5000\n" + perf("desk.dino", 0.6, 3, 5000))
    s2 = score(log2)
    assert s2["v2_ok"] == 2, s2
    # 3) a low window with no alarm is never excused; a [PF] gap is reported
    log3 = "\n".join(["[RT] start desk.dino 1.0.0: ok", "[PF] 1 140 5000", perf("desk.dino", 28.0, 140, 5000),
                      "[STORE] receiving package (local) t_ms=1", "[PF] 5 20 5000", perf("desk.dino", 4.0, 20, 5000)])
    s3 = score(log3)
    assert s3["v2_ok"] == 1 and not s3["capture_complete"] and s3["pf_missing"] == 3, s3
    assert parse(log3)[0][1]["cat"] == "b"
    assert not score(re.sub(r"^\[PF\].*\n", "", log, flags=re.M))["capture_complete"]
    assert not score(log.replace("[PF] 4 145 5000", "[PF] 4 144 5000"))["capture_complete"]
    print("h9_fps_analysis selftest: 5/5 passed")
    return 0


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("run_dir", nargs="?")
    ap.add_argument("--out", default=None)
    ap.add_argument("--selftest", action="store_true")
    args = ap.parse_args()
    if args.selftest:
        return selftest()
    if not args.run_dir:
        ap.error("run_dir is required")
    text = report(args.run_dir)
    sys.stdout.write(text)
    if args.out:
        open(args.out, "w").write(text)
    return 0


if __name__ == "__main__":
    sys.exit(main())
