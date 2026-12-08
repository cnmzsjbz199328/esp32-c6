# Independent review: bounded binary32 trig reduction and C wrapper fast path

Date: 2026-12-06. Snapshot: `/tmp/c6desk-review-trig`. Offline code inspection and existing host tests only; no device/serial/flash access or new attack samples.

## Independently rerun E1 checks

`OUT=/tmp/c6desk-review-trig/host-build bash Desk/test/run_host_tests.sh` passed: runtime 157, float math 2,471,236, gesture 19, pairing 29, repository 191 checks, zero failures. Float test observed worst difference one binary32 ULP against the host double-precision sin/cos reference (threshold two). Output: `host-tests.log`.

## Numerical implementation assessment

For finite binary32 inputs with 128 <= |x| <= 2^20, n is approximately x*2/pi rounded to a nearest integer. Its magnitude is at most about 667,545, well inside int32 range and within 20 integer bits. The 33-significant-bit high pi/2 component multiplied by this n fits binary64's 53 significant bits; the low component compensates the omitted part. The nearby high-part subtraction benefits from exact cancellation in binary64. Reducing the residual to binary32 before calling platform sinf/cosf is consistent with a binary32 result, subject to the measured error bound rather than a claim of universal correct rounding.

Negative n is intentionally converted to uint32 before quadrant modulo four; this yields the correct modular quadrant. Cosine's extra quadrant increment and sign handling are consistent with sin/cos angle identities. Nonfinite inputs, zero (including negative zero), tiny values and out-of-range arguments use the unchanged platform libm path. The comparison predicate sends NaN to fallback before integer conversion. The bounded branch cannot overflow the int32 conversion.

The existing test covers a million deterministic randomized inputs, regularly sampled quadrant boundaries with adjacent float neighbors, thresholds and exceptional values. It is strong sampled E1 evidence, not exhaustive binary32 enumeration or a proof of <=2 ULP on the device's different libm/compiler. The comment “proven range” is justified for integer/product width, but should not be read as a formally proven error bound for every output.

Retain ordinary IEEE floating-point evaluation: do not enable fast-math/reassociation that can recombine high/low subtraction and defeat compensated reduction. Static assertions for FLT_RADIX=2, FLT_MANT_DIG=24 and DBL_MANT_DIG>=53 would make the assumptions explicit. The target runtime uses LUA_32BITS, so replacing only math.sin/cos preserves its numeric width; vendor lmathlib remains unchanged.

The retained mathbench log supports the specific observation that baseline libm slows greatly for bases 1000/10000 on the measured 160-MHz device. It does not itself prove the new implementation's target speed or long-run benchmark performance; those are pending E2.

## Wrapper assessment

The zero-upvalue fast path identifies originals using lua_getupvalue, retains the original function as its own private upvalue, calls it directly on the current argument stack, and wraps only the last returned result range. That matches the C API result convention; argument/intermediate values beneath returned results are not mistakenly wrapped. Stateful originals still execute through lua_call with their complete original closure, retaining gmatch/random state. The weak cache/identity behavior and all existing runtime tests pass.

This fast path is appropriate for the currently exposed non-yielding API (no coroutine library). It must be reconsidered if yielding C functions/continuations are later exposed, since direct calling shares the wrapper's C frame. No new C++ RAII object crossing a Lua longjmp was introduced in the inspected fast path. Entry/exit budget checks remain intact. String metatable C entries are now wrapped during setup, closing the previous static coverage omission.

Target C stack cost has changed again, so independently measured device stack probes remain necessary; earlier stack evidence is not transferable to this layout.

## Provenance and limits

The split constants match `pio2_1` and `pio2_1t` in the primary fdlibm source: https://netlib.org/fdlibm/e_rem_pio2.c . The inspected short bounded binary32 implementation differs from that file's full double-precision multi-stage reduction. Mathematical constants and a named numerical method are not themselves evidence that implementation text was copied. Keep the attribution/source URL. If any implementation text was actually copied or adapted from fdlibm, preserve its Sun copyright/permission notice as required by that source; this review cannot certify unrecorded authoring provenance.

Verdict: the numerical-width/boundary logic and wrapper fast path are acceptable at the tested E1 scope; no new blocking implementation defect was identified. Target accuracy/speed, updated stack safety, concurrent input A6 and final regressions remain pending. No phase-A overall pass is issued.
