# Independent recheck: host execution budget changes

Date: 2026-12-06. Snapshot: `/tmp/c6desk-review-budget`. No device, serial or firmware operations; no new attack samples. Existing host tests were independently rerun with isolated output: runtime 157, gesture 19, pairing window 29, repository 191 checks, zero failures (`host-tests.log`).

## Changes verified

The weak-key/weak-value cache maps original C function closures to bounded wrapper closures. Wrappers hold the original closure as an upvalue and invoke it through Lua rather than extracting/calling its raw lua_CFunction, preserving original C upvalues such as gmatch iterator state. Returned C iterator functions are wrapped, already wrapped functions are recognized, and the cache preserves the existing pairs/next function identity when those wrappers remain reachable. Existing identity/iterator/GC tests pass.

Wrappers check time on entry and exit; callback/protected-trampoline success is separately checked before clearing the deadline. The fake-clock graphics test verifies a small amount of Lua work spending 300 ms in C is classified as a timeout. Sticky killed state continues through app-visible pcall wrappers; recovery persistence is a separate system-only protected operation.

Graphics counts are charged by `G()` and reset once per frame, spanning update/draw and following keys. Gradient suboperations call G for each band. IO charging, periodic serialization checks, 256-byte script/image chunks, save-frequency/callback limits and persisted-data quota checks address the concrete earlier static findings. Current-quota downgrade fails without overwriting the original store in existing tests. NUL escaping and decoding are included in size accounting and covered by the retained tests.

New IO/checkpoint longjmps do not cross newly introduced C++ RAII locals in the inspected bindings. Image header FILE is closed before charging/raising; ongoing pixel/script FILE is owned by Internal::rf. Save/load FILE is owned by Internal::io. Both call and protectedCall close these resources after pcall returns before recovery; closeVm is a final fallback. The protected entry parser captures parse errors before invoking any message handler at the C-call depth limit.

## Remaining correction

**The claim that every reachable C function is wrapped is not yet true.** `luaopen_string` constructs a separate string metatable with C arithmetic metamethods (`lstrlib.c`, stringmetamethods around line 330). setup_env wraps library tables and globals, but not this metatable. The ordinary getmetatable result is a table; bounded_call only wraps direct C function return values, not functions inside returned tables. Consequently the original C metamethod closures remain reachable and can also be invoked by VM string arithmetic without the new binding entry/exit wrapper. This is a static coverage gap, not a separately executed attack result. Wrap the string metatable C entries during setup (preserve its __index library link), or otherwise ensure these original closures receive equivalent checks. Simply hiding the metatable does not cover VM invocation of the methods.

## Required evidence/documentation before acceptance

- Rerun on-device stack probes and negative regressions after this substantial wrapper change. The added bounded_call/lua_call layer changes C stack costs and effective recursion depth. Prior 32-KB stack margins cannot be reused as evidence for the new closure stack shape, even with the same LUAI_MAXCCALLS setting. Host nesting success is not a target-device stack certification.
- Update API documentation for the 4096 drawing limit, 512-KiB callback IO accounting, and store.save returning false when limited (once per callback, at most once per second; lifecycle saves differ). The current API still promises “write now”. State that automatic persistence is attempted and may fail under the independent IO/time budget; do not unconditionally promise all values survive every failure.
- Correct the store_write comment that currently says “never raises”: it now calls budget checks that can raise. Retain the longjmp-safe ownership contract explicitly.
- This remains cooperative enforcement. One blocking stdio/Flash/library call may complete after its deadline; the wrapper then rejects it. Newly added checks prevent repeated unnoticed C work, but cannot guarantee hard preemption inside one call. Document and measure that bound rather than claiming exact wall-time interruption.
- Retain the failed A6 input measurements and continue candidate E2 testing; this recheck does not accept A6 or phase A overall.

Verdict: the main defensive budget changes pass existing E1 tests and close most earlier gaps; string metatable coverage and candidate device-stack evidence remain outstanding. No final phase-A pass is issued.
