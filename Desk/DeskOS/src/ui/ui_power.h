// C6-only power diagnostics (serial). Kept out of the shared ui/ui.h, which
// the S3 project reuses unchanged.
#pragma once
#include <stdint.h>
namespace ui {
// Forced real light sleep with a timer wake (1-60 s), even with a USB host
// attached; for diagnostics only (USB serial goes silent while asleep).
void powerTestSleep(uint32_t wake_s);
// Jump to the sleep warning on the normal policy path: no timer wake; with a
// USB host attached the board must stay at screen-off.
void powerTestIdleSleep();
}  // namespace ui
