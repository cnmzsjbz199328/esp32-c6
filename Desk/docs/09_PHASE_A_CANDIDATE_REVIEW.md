# Phase A independent candidate review — revision 3 (interim)

Date: 2026-12-06. Snapshot: `/tmp/c6desk-review-r3`. Reviewer: independent `phase_a_review` agent. **Overall result: NOT YET ACCEPTED.** This interim review awaits final device API/stack evidence and adequate A6 key-latency measurement.

Only snapshot code, existing tests and retained logs were read. No new attack sample was constructed or run. No serial port, flashing or device HTTP operation was used.

## E1 recheck

`OUT=/tmp/c6desk-review-r3/host-build bash Desk/test/run_host_tests.sh` passed: runtime 135, gesture 19, pairing window 29, repository 191 checks, zero failed (`host-tests.log`).

The new `store.get` implementation records whether a default argument exists before pushing the private registry table. Missing values without a default now return the nil already at the top of the Lua stack; the private table is not returned. Existing missing/default/delete tests pass. The startup deadline is derived from the original startup timestamp, and init gets only the remaining budget after parsing/top-level execution. The existing shared-startup regression passes. These specific fixes are accepted at E1.

The scheduling change fixes loop task priority at 2 and yields at least 5 ms per loop, with input at 3 and HTTP at 1. Its device effects require the reviewed E2 logs; code inspection alone does not certify latency.

## A6 evidence assessment

New benchmark source hash is documented as identical to the initial workload. The retained candidate benchmark log shows ten successful install/uninstall operations over 31.7 seconds and no reported reset. Complete five-second foreground windows report 26.2, 21.9, 19.5, 20.8, 20.4 and 20.5 FPS; the final 1.338-second window reports 19.4 FPS. These exceed the unchanged 15 FPS window-average threshold. The pre-upload 26.9 FPS window is excluded. Counter upload windows report 23.7 and 24.5 FPS, with update+draw averages 1.866 and 1.921 ms, below 10 ms. Benchmark free heap reaches 152,100 B and maximum block reaches 124,916 B, above 60/32 KB; retained boot minimum is 140,424 B. Upload time increased versus the old candidate but remains finite: average 1,771 ms and maximum 2,117 ms. These logs support the sampled window-average FPS, heap and counter-work requirements.

**Key response requirement is still insufficiently measured.** The maximum reported 51 ms benchmark/28 ms counter samples are genuine values in the logs, but `measure_upload.py` calls `/api/key` synchronously before each `/api/apps/install`. It does not generate keys at varied phases during the blocking upload. Additionally HTTP keys travel via `busPost(Cmd::Key)` and get their edge timestamp only when the loop consumes that message and calls `buttonsInject`; prior command-queue delay is not included. Therefore these values prove only injected-edge-to-flush behavior for the recorded events, not the required response under arbitrary upload contention.

One benchmark flush took 118,591 us. That is not itself a measured key-latency failure, but it confirms why extrapolating the sampled 51 ms into a general <=100 ms result is unsafe. No FPS requirement is changed to a per-frame limit here: FPS is assessed over complete windows as above.

To close this gap, retain timestamped input-task edges (or real button events) occurring throughout the upload/Flash-write interval, with latency carried through the existing edge queue to the completed screen flush. Use the original event timestamp, not loop consumption time; document debounce/5-ms sampling limitations. Report maximum, sample count, dropped events and upload overlap. If a value exceeds 100 ms, keep A6 failed and fix it rather than changing the threshold. Firmware test injection can establish an explicitly scoped software-path E2 result but cannot certify physical electrical-to-pixel latency by itself.

## Pending final decision

- Final candidate API/negative regressions and stack-probe logs, associated with the reviewed app image/source hashes.
- A6 concurrent-input measurement described above. Existing FPS/heap improvements alone do not close every A6 metric.
- DA6 real-phone acceptance remains pending; no real-phone claim is made. E3 remains later work and short logs cannot satisfy it.

Phase A must remain DOING until these are independently evaluated. This report does not authorize a passed phase-A commit.
