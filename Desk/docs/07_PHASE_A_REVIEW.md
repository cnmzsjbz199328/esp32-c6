# Phase A independent review — initial snapshot

Date: 2026-12-06. Snapshot: `/tmp/c6desk-review.KCuF7m`. Reviewer: independent `phase_a_review` agent. Result: **NOT ACCEPTED**. This conclusion applies only to the initial snapshot, not later changes in the working repository.

No serial port was opened, no firmware was flashed, and no device HTTP request was sent. Only snapshot files and local host tests were used. AGENTS.md was not changed.

## Verification completed (E1)

- `OUT=/tmp/c6desk-review.KCuF7m/host-build bash Desk/test/run_host_tests.sh`: runtime 129/129, gesture 19/19, repository 191/191; UBSan, all passed. Output: snapshot `host-tests.log`.
- `OUT=... ~/.venvs/esp32-c6/bin/python Desk/test/tools_test.py`: 3 tests passed, including Python package/device installer cross-check.
- `node Desk/test/page_pack_test.js .../page.mapk`: SHA-256 checks passed at nine input lengths; 362-byte package generated. Python `mapk.py verify` and local `repo_test --install` both accepted it.
- Read the implementation plan, evidence, app API and README; reviewed runtime, Lua collector entry points, package/path parser, installer/transaction recovery, app service locking, HTTP routes and authorization, and raw evidence logs.

## Acceptance blockers

1. **Image userdata exposes a mutable metatable, bypassing the finalizer restriction.** `setup_env_c` creates `desk.img` without `__metatable`; `gfx.image` applies that shared metatable to subsequent userdata. App code can mutate it, including its finalizer field. Lua finalizers disable hooks, so the existing `setmetatable` check does not cover this route. A local host reproduction performed before the instruction to stop new attack testing reached runtime stop and did not return before the four-second process alarm (`review-gc.log`; expected exit budget is 200 ms). No device was involved. Protect this metatable before exposing any image, and add defensive regression coverage for image metatable opacity and normal image draw/close behavior. The parent reports a fix in the working repository; it is outside this snapshot and requires review of the new snapshot.

2. **A6/A-GATE remains below its stated threshold.** Raw `a3_bench_upload_hwsha_20261206_163430.log` reports 13.3 FPS during upload, below 15 FPS. `06_EVIDENCE.md` records the failure accurately, but its A7 paragraph and `00_PLAN.md` A7 status still declare runtime/API frozen and phase A complete. The plan explicitly makes freezing conditional on A6. Keep A6/A7 pending until equivalent workload evidence reaches the unchanged threshold, or obtain an explicit user-approved change to scope; future phase E retesting is not evidence of current acceptance.

## Additional findings requiring correction or explicit tracking

- **Pairing wrong-attempt counter can be reset before lockout (code inspection).** `authStartPairing` creates a new code and resets `s_wrong` after the three-second restart gap even while an existing two-minute window remains active. `/api/pair/start` is unauthenticated. A caller can repeatedly restart before the fifth incorrect attempt, avoiding the documented five-wrong-attempt lock. Preserve wrong-attempt accounting across window restarts, or refuse to rotate/reset an active window; host-test window expiry, restart, five errors and lock expiry. No new attack sample was run for this finding.
- **Arithmetic host binding needs hardening (code inspection).** `s_random` computes signed `hi - lo` before converting to uint32_t and may add a signed result to `lo`; valid full-range 32-bit arguments can overflow C++ signed arithmetic. `clamp255` also casts NaN to int because both comparisons are false. Use unsigned arithmetic for interval spans/results and reject nonfinite colour inputs before conversion. These findings were not separately executed.
- **`collectgarbage('step', ...)` has an unchecked integer argument (code inspection only).** Wrapper passes it into Lua, whose `LUA_GCSTEP` performs `data * 1024 + debt` in signed `l_mem`. On the 32-bit target this can overflow. Clamp/reject step arguments before Lua sees them and cover bounds in host tests. Collector work itself ends at a cycle boundary in the inspected implementation; this review does not claim an independently reproduced unbounded collector loop.
- **Performance diagnostics contain invalid samples.** `a6_upload_measure_20261206_163055.log` contains zero-frame lines at 429496729.5 FPS and short-window 66.6/90.9 FPS values. The documented upload samples (25.9 and 27.4 FPS) do match raw lines. Fix zero/short-window handling and state sample inclusion rules before using this instrumentation for new acceptance evidence.
- The claim that all bad scripts were handled without watchdog needs qualification: evidence itself correctly retains the earlier deep-stack watchdog incident and subsequent correction. State that final post-fix tests showed no reset, rather than implying no historical reset.

## Non-blocking observations and limits

- Existing mutation/status/log/settings/Wi-Fi/time/reboot routes require the token. Pairing start is an additional public endpoint beyond the plan's abbreviated public-route list and should be documented explicitly.
- Package paths reject traversal/absolute paths/hidden segments; installer bounds package, manifest, files and streaming buffers, verifies whole/file hashes, stages before switching, and serializes mutations through app service locking. Existing repository tests exercise transaction recovery. This is code and host evidence, not physical power-loss certification.
- Raw final API log reports 56/56 as documented. Counter and bench performance values, known stack incident and unresolved USB reset are present in retained logs. The keyword scan found no explicit credential values; it is not proof against arbitrary unlabeled secrets.
- Real-phone acceptance remains pending under DA6. Physical power-loss, live performance, and later stages are outside this offline review.

Resubmit a fresh snapshot after fixes and new A6 evidence. Do not mark phase A accepted or commit it as accepted on the basis of this initial review.
