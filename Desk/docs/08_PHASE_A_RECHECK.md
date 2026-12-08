# Phase A independent recheck — revision 2

Date: 2026-12-06. Snapshot: `/tmp/c6desk-review-r2`. Reviewer: independent `phase_a_review` agent. Scope: defensive fixes raised in the initial review, existing offline tests and evidence status. **Code fixes below are accepted at E1; phase A overall remains WAITING FOR A6 E2 EVIDENCE.** This is not authorization to declare phase A accepted.

No attack samples were constructed or executed during this recheck. No serial access, flashing or device network requests were performed. The original repository and AGENTS.md were not modified.

## Independently rerun tests

`OUT=/tmp/c6desk-review-r2/host-build bash Desk/test/run_host_tests.sh` completed successfully under UBSan and the runner's hard time limits:

- runtime: 131 checks, zero failed;
- gesture: 19 checks, zero failed;
- pairing window: 29 checks, zero failed;
- repository: 191 checks, zero failed.

Output: snapshot `host-tests.log`. `OUT=... ~/.venvs/esp32-c6/bin/python Desk/test/tools_test.py` also passed all three tests with the freshly built repository installer helper.

## Findings resolved in this snapshot

1. Image userdata metatable is protected with `__metatable = "protected image"` before any script image is exposed. Without the debug library, ordinary `getmetatable` no longer reveals the shared table. Existing image regression tests check opacity, rejection of userdata metatable replacement, another image using the same protected metadata, normal draw/GC and shutdown. The initial review's image-finalizer route is closed by code inspection and the defensive tests.
2. `sys.random` computes the interval width in unsigned arithmetic and its final result using int64_t, avoiding the prior signed 32-bit subtraction/addition overflow. Existing bounds tests cover the full signed range and endpoint singleton ranges. Colour input rejects nonfinite values before integer conversion; NaN and infinity rejection are covered.
3. `collectgarbage("step", n)` rejects n outside 0..64 before passing it into Lua. This bounds the prior 32-bit `data * 1024` arithmetic concern. Tests cover negative, above-limit and largest signed arguments, and allowed zero/64 values. This accepts the specific defensive fix, not a blanket guarantee about all C-function execution duration.
4. `PairWindow::start` returns Existing during an active window, so repeated public pairing starts neither rotate its code nor reset attempts/expiry. `authStartPairing` uses that result correctly while holding its lock. Existing tests cover repeated starts after each of four incorrect attempts, fifth-attempt lockout, the exact 60-second lock boundary, two-minute expiry, explicit close, and uint32 time wrap. This fixes the previously identified lock-reset route.
5. `perfLog` has an explicit force argument; the serial measurement command uses it. Forced zero-frame or <1-second samples reset without printing; normal windows wait five seconds. FPS uses a 64-bit numerator and output now includes frame count and window duration. These changes address the bogus zero/short-window samples by inspection. The implementation's measured validity still depends on the next device log; no live performance claim is made here.
6. Plan A7 is now DOING; the API document says candidate. The appended plan/evidence corrections explicitly supersede historical completion/freeze text. This resolves the misleading current acceptance claim without deleting retained historical findings. A7's evidence cell still contains historical "frozen" wording; cleaning that cell would improve clarity, but the explicit DOING status and superseding entry prevent it from constituting a current acceptance claim.

## Still pending

- **A6 remains an acceptance blocker.** Retained initial measurements are 12–13.3 FPS versus the unchanged 15 FPS requirement. New firmware/workload logs are not in this snapshot. Supply representative simultaneous network/upload/foreground measurements, complete-window frame counts/durations, heap and key latency, and upload completion times. An alternate task-priority experiment must also retain usable HTTP behavior; a stopped experiment cannot establish a pass.
- Host tests do not establish device stack margins or on-device timing after these changes. Rebuild and relevant E2 regression evidence must be associated with the actual candidate reviewed for acceptance.
- Real-phone steps remain pending under DA6; physical power-loss tests remain separate. Earlier deep-stack and unexplained USB reset evidence must remain visible and be observed in later E3.

Conclusion: the specific initial defensive code findings have been addressed in revision 2, with existing offline tests passing. Final phase-A acceptance is withheld pending independent review of new A6/device regression evidence. No threshold was relaxed.
