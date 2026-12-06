# Independent static review: isolated flash-suspend SDK experiment

Date: 2026-12-06. Snapshot: `/tmp/c6desk-review-sdk`. No SDK build was run, no device/serial/flash operations were performed, and no new attack samples were created. The existing `measurement_test.py` was rerun: six tests passed.

**Result: the supplied evidence supports a capability-gated experiment, not phase-A acceptance or verified device operation.**

## Capability evidence

The retained esptool logs identify ESP32-C6FH8 revision v0.2, flash manufacturer 0x20/device 0x4017 (8 MB), and SFDP byte at decimal offset 50 (0x32) equal to 0xf9. Its bit 3 is set. In the provided pinned IDF generic driver, manufacturer 0x20 receives suspend capability only when this SFDP bit is set. No XMC-C force override is needed for the observed value. A failed SFDP command leaves the initialized data byte zero, which does not grant capability in this path.

The provided Kconfig describes the C6 silicon revision restriction and discourages force overrides. It does not include the actual silicon-revision validation implementation. Therefore this review confirms the observed revision and flash capability logic, but does not claim independent inspection of the runtime CPU-revision guard; include that source/line or relevant generated diagnostic in the experiment record.

`sdkconfig.desk` enables automatic suspend, leaves both force flags disabled, preserves task scheduling during suspend, and uses the IDF default 50-us tSUS. This matches the intended concurrency experiment. It is not an independent flash-datasheet certification of that timing value. No driver source is patched to bypass hardware checks.

## Build and configuration review

- SDK sources, tools and virtual environments are placed under the isolated task work directory. The script does not overwrite the installed Arduino core/SDK. Only the repository build pointer and generated artifacts are updated.
- Lib-builder, IDF, Arduino and TinyUSB revisions are pinned; IDF submodules are initialized at their recorded revisions. Explicit common/C6/debug/QIO/80-MHz/default configuration ordering is present. Existing sdkconfig is removed before regeneration to avoid its old values overriding the experiment defaults.
- `set -euo pipefail` is active; a final AUTO_SUSPEND check and rejection of enabled FORCE flags gate writing `build/desk_sdk_path`. The bootloader target is explicitly regenerated/copied.
- Application build selects the custom SDK using `compiler.sdk.path`, checks image size and C6 Chip ID. The current script only checks that the custom SDK's sdkconfig exists; it does not independently validate all experiment conditions for an arbitrary supplied DESK_SDK path.

Before treating an output as reproducible candidate evidence, record full resolved source commit IDs, dirty status/diff and submodule status, Python/tool versions, generated sdkconfig and key output hashes. `git checkout` alone can preserve compatible local modifications, so dirty worktrees should be rejected or explicitly recorded. Verify generated config also has scheduler-disable off, ROM implementation off, tSUS=50 and esp32c6 target; the existing script asserts only AUTO_SUSPEND and FORCE conditions.

Use an isolated/clean Arduino build path when switching SDKs and retain verbose compile/link evidence showing headers, libraries and bootloader come from the intended SDK. The same output directory alone is not proof that cached objects were rebuilt with new headers. Confirm the generated app and flashed bootloader are from the same supported candidate, especially before later OTA tests.

## Acceptance state

The standard-SDK concurrent-input run remains a genuine failure (reported maximum 258 ms); no script or configuration change supersedes that measured result by itself. New SDK E2 evidence must rerun workload FPS, heap, complete per-session input accounting/maximum latency, successful install/uninstall, final API regressions and stack checks against recorded candidate hashes. Later E3 and physical tests remain distinct.

The revised measurement code accepts only successful installation logs, validates installation/uninstallation JSON success in the driving tool, and requires first/last input-time coverage in addition to session count reconciliation. Those changes address the prior failed-workload/late-summary concerns by inspection. The six existing offline tests pass. No overall phase-A pass is issued.
