// Internal-flash file system (LittleFS on partition "appfs", mounted at /fs)
// and the crash bookkeeping that protects against boot loops.
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace sys {

constexpr const char *kFsRoot = "/fs";

bool fsBegin(char *recover_log, size_t loglen);  // mount (format if blank), dirs, journal recovery
uint64_t fsTotal();
uint64_t fsUsed();
uint64_t fsFree();
bool fsFormat();

// ---- boot guard ----------------------------------------------------------
struct BootInfo {
    int reason;               // esp_reset_reason_t
    const char *reason_name;
    bool abnormal;            // panic / watchdog
    char crashed_app[41];     // foreground app when an abnormal reset happened
    uint8_t abnormal_streak;  // consecutive abnormal resets within 30 s of boot
    bool safe_mode;
    bool power_on;            // cold start: RTC memory was lost
};

void bootGuardBegin(bool force_safe);
const BootInfo &bootInfo();
void bootGuardAppStarted(const char *id);
void bootGuardAppStopped();
void bootGuardHealthy();      // after 30 s of uptime
uint8_t appCrashCount(const char *id);
void appCrashClear(const char *id);

}  // namespace sys
