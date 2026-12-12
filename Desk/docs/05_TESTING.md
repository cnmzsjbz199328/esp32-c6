# 05 · C6 Desk testing: levels, commands, and the formal E3 run

Evidence levels (from `00_PLAN.md`): E0 design · E1 build/host test/log replay · E2 single on-device check · E3 continuous or fault-scenario run. A pass at one level is never reported as a higher level.

## Commands

| What | Command | Level |
|---|---|---|
| Host tests (runtime, budgets, packages, timer, time zones, games, catalog) | `bash Desk/test/run_host_tests.sh` | E1 |
| Package and catalog tools (negative samples cross-checked against the device installer code) | `OUT=/tmp/desk_host_build ~/.venvs/esp32-c6/bin/python Desk/test/tools_test.py` (after the host tests) | E1 |
| Phone API suite (auth, negative packages, lifecycle, storage isolation) | `DESK_HOST=192.168.0.104 ~/.venvs/esp32-c6/bin/python Desk/test/api_test.py` | E2 |
| Phase scripts | `Desk/test/{timer_*,d_*,e_games,f_store,g_catalog}_test.py` (see each docstring) | E2 |
| Device smoke over USB serial (H3): `:smoke` prints `[SMOKE] PASS/FAIL <check>` and `[SMOKE] END passed=N expected=N` | `~/.venvs/esp32-c6/bin/python Desk/test/h3_smoke_test.py [--exit-app]` (no app may be open; `--exit-app` exits the app only when no timer alert is open) | E2 |
| Phone API latency with a slow app open (R-H-HTTP) | `DESK_HOST=192.168.0.104 ~/.venvs/esp32-c6/bin/python Desk/test/h_busy_latency_test.py --tag NAME` | E2 |
| Formal continuous run | `DESK_HOST=192.168.0.104 ~/.venvs/esp32-c6/bin/python Desk/tools/e3_run.py --minutes 65` | E3 |
| Co-op shared core: wire golden bytes, rules, two-session simulation incl. 100-game fault matrix | part of `run_host_tests.sh` (`coop_wire_test`, `coop_game_test`, `coop_session_test`); `python3 Desk/tools/coop_peer.py --selftest` | E1 |
| Co-op on one board: practice levels/roles, pause, alarm cover, exit, radio loan/return, install-busy refusal, 20 cycles, soak | `DESK_HOST=<ip> ~/.venvs/esp32-c6/bin/python Desk/test/coop_device_test.py OUTDIR [--only ...] [--minutes 10]` | E2 (autoplay and injected keys, not physical buttons; no second radio) |
| Co-op session over the USB test link: golden replay, mismatched invites, handshake, PREPARE/READY/COMMIT, duplicate/stale inputs, link loss, BYE | `~/.venvs/esp32-c6/bin/python Desk/tools/coop_peer.py --port <port> run OUTDIR` | E2 (USB, not ESP-NOW) |

Use the board's IP address: `c6desk.local` costs about 5 s per request on this Mac (mDNS lookup). Only one program may own the serial port at a time.

## Formal E3 run (H9), defined before running

**Round** (about 2 minutes): start a 30 s countdown and play Dino Jump with injected taps; stop tapping, let the alarm cover the game, acknowledge it, check the game resumed, pause and resume in-game, exit with B hold. Play Airplane while a package (`test.e3counter`, a new version every round) is uploaded and installed; exit. Open a system page and go back. Every second round, uninstall the counter keeping its data. A status poller requests once per second after each response throughout; the serial port is captured for the whole run.

**Pass criteria** (all must hold; the script prints each with its numbers):

1. Duration: device uptime advanced at least 3600 s.
2. No reset: uptime never went backwards; no `[BOOT]` or `Guru Meditation` in the serial log.
3. Every status poll answered (HTTP 200).
4. Wi-Fi state `connected` in at least 99 % of polls.
5. Every install/uninstall API call succeeded.
6. Every round: the alarm was shown over the running game and the game was running again after acknowledgement.
7. Every round: the install during play succeeded.
8. Free heap after exiting the games: the last round within 2 KB of the first.
9. Free heap after exits: least-squares slope above −16 B per round.
10. `min_free` never below 60 KB (the runtime keeps a 48 KB floor for itself).
11. Game frame rate: at least 95 % of the 5 s `[PERF]` windows at 25 FPS or more (windows that contain the install or the alarm are included, not filtered out).

Output: `Desk/logs/h9_e3_<stamp>/` with `serial.log`, `status.csv`, `rounds.jsonl`, `result.json`, and the line `[E3] END passed=N expected=11`.

### Criteria version 2 (2026-12-07, for runs after this date)

Version 1 above judged `h9_e3_20261207_103211`; that run stays **FAIL (10/11)** and is not re-scored. Reason for the revision (evidence `Desk/logs/h9_fps_analysis_20261207.txt`, made with `Desk/tools/h9_fps_analysis.py`): all 45 windows below 25 FPS were windows in which the timer alarm overlay paused the game (one per captured round, paused 4.4–5.0 s between `[TIMER] due` and `action=ack`). The runtime runs no frames while paused, so frames per 5 s of wall time measured the pause, not the game. Over the time the game was not paused those windows ran 28.4–29.3 FPS. The 46 windows that contained a concurrent install were all at 27.7 FPS or more. The same analysis found that the serial capture missed 87 windows (`[PF]` sequence 311 → 399, about 605 s), so criterion 11 had been computed on an incomplete log.

Changes (everything else, including the 95 % and 25 FPS thresholds, is unchanged):

- **11 (v2).** At least 95 % of the 5 s `[PERF]` windows of the games at 25 FPS or more. A window that overlaps a timer-alarm pause is scored by the game's frame rate over its *running* time: all windows of the same app run from the one open at `[TIMER] due` to the one that contains `[TIMER] action=ack` are pooled, and the paused time (`ack − due`, device monotonic µs) is subtracted from their total length. The pooled rate is applied to each of those windows. Windows with installs, uploads or NVS writes are scored as measured, never excused. An alarm without an `ack` in the log is scored as measured. The raw (v1) count is still printed next to the result.
- **12 (new).** Serial capture complete: the device's `[PF]` window sequence numbers in `serial.log` are contiguous and paired one-for-one with matching `[PERF]` frame counts/window lengths; each game has exactly one successful start and stop per round. Empty PF logs or a truncated run fail. A gap means some windows (and possible `[BOOT]`/panic lines) were not observed, so the run cannot pass.

The script prints `[E3] END passed=N expected=12` and writes `criteria_version: 2` and the per-window score into `result.json`. Check the scorer itself with `python3 Desk/tools/h9_fps_analysis.py --selftest`.

**Not covered by E3** (needs a person, recorded in `00_PLAN.md` §8): real phone, physical button feel, LED visibility, power removal during install or timing.

Runs shorter than 60 minutes use `h9_preflight_<stamp>/`; their duration and insufficient-sample failures are intentional and cannot establish E3. Other failures still count.

## H8 repeated fault-scenario run, defined before running (2026-12-07)

`DESK_HOST=192.168.0.104 ~/.venvs/esp32-c6/bin/python Desk/test/h8_fault_repeat.py --rounds 20`. One round runs the existing `api_test.py` groups `bad_scripts` (syntax error, runtime error, endless loop, `pcall` loop, Lua memory exhaustion, huge string, pattern bomb), `bad_packages` (incompatible API, checksum, illegal path, 300 KB upload, garbage, oversized manifest, upload cut off half way) and `storage` (per-app store, quota refusal, update keeps data). Pass criteria (all must hold):

1. All rounds complete without an exception, and every check of every round passes.
2. No reset: uptime strictly increasing between rounds, reset reason unchanged, no `[BOOT]`/`Guru Meditation` in the serial capture.
3. Idle free heap after each round: last within 2 KB of the first, least-squares slope above −16 B per round.
4. `min_free` never below 60 KB.
5. Serial capture complete (nonempty paired `[PF]`/`[PERF]` windows, sequence contiguous). Short fault scripts may emit no windows: this is unproven capture, never PASS.

Output `Desk/logs/h8_fault_<stamp>/` (`serial.log`, `rounds.jsonl`, `result.txt`) and `[H8] END passed=N expected=7`. Not covered: power removal during an install (H10, needs a person) and a full file system (host E1 only).
