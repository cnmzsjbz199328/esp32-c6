# 05 · C6 Desk testing: levels, commands, and the formal E3 run

Evidence levels (from `00_PLAN.md`): E0 design · E1 build/host test/log replay · E2 single on-device check · E3 continuous or fault-scenario run. A pass at one level is never reported as a higher level.

## Commands

| What | Command | Level |
|---|---|---|
| Host tests (runtime, budgets, packages, timer, time zones, games, catalog) | `bash Desk/test/run_host_tests.sh` | E1 |
| Package and catalog tools (negative samples cross-checked against the device installer code) | `OUT=/tmp/desk_host_build ~/.venvs/esp32-c6/bin/python Desk/test/tools_test.py` (after the host tests) | E1 |
| Phone API suite (auth, negative packages, lifecycle, storage isolation) | `DESK_HOST=192.168.0.104 ~/.venvs/esp32-c6/bin/python Desk/test/api_test.py` | E2 |
| Phase scripts | `Desk/test/{timer_*,d_*,e_games,f_store,g_catalog}_test.py` (see each docstring) | E2 |
| Formal continuous run | `DESK_HOST=192.168.0.104 ~/.venvs/esp32-c6/bin/python Desk/tools/e3_run.py --minutes 65` | E3 |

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

**Not covered by E3** (needs a person, recorded in `00_PLAN.md` §8): real phone, physical button feel, LED visibility, power removal during install or timing.

Runs shorter than 60 minutes use `h9_preflight_<stamp>/`; their duration and insufficient-sample failures are intentional and cannot establish E3. Other failures still count.
