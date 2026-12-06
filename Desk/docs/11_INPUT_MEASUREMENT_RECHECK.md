# Concurrent input measurement recheck

Date: 2026-12-06. Snapshot: `/tmp/c6desk-review-input2`. Independent offline review; no device requests, serial/flash access or new attack samples.

The six existing checks in `test/measurement_test.py` were independently rerun and all passed.

The changes address the prior methodology findings: measurement IDs are carried from the authenticated command through scheduled input edges and screen-flush records; start/stop HTTP results are checked; every producer summary must uniquely match a session; producer queued totals must equal all recorded rendered counts for that session; drops fail; unknown batch IDs/missing summaries fail; boundary-overlapping batches are included conservatively; each upload requires at least four overlapping batches spanning its four time quarters; producer end must cover installation completion. Thus missed/lost tail events and prematurely completed sequences cannot silently pass the intended recorded run.

The due timestamp retains input-task scheduling delay, common queue delay and foreground work through completed flush. Oldest event per batch conservatively bounds its members. This is accepted as a **sampled software scheduled-edge-to-flush measurement method**. It does not certify physical button sampling/debounce or actual pixel response. No live result is accepted in this code-only recheck.

One correction remains before relying on successful workload results: `post()` returns error JSON after HTTPError, but the main tool does not check install response `ok` and uses a fallback app ID before uninstalling. The parser recognizes any install-completion log, including failures. Require each install response to be successful and match the intended package ID, and require successful uninstall; otherwise abort the run. Independently inspecting raw logs for ten successful operations can identify this in a specific existing run, but the reusable tool itself must reject failure responses.

Additional scope: the parser uses ordered, non-wrapping device millisecond values and trusts firmware-generated record arithmetic. That matches short runs at normal uptime; runs spanning millis wrap require normalization or explicit rejection. It does not automatically prove worst-case latency at every unsampled instant. Final A6 evaluation still requires raw candidate performance, accounting and latency logs, with the original <=100 ms threshold unchanged.
