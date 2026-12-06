#include "storage.h"

#include <Arduino.h>
#include <LittleFS.h>
#include <esp_attr.h>
#include <esp_system.h>
#include <string.h>

#include "../core/repo.h"
#include "settings.h"

namespace sys {

bool fsBegin(char *log, size_t loglen) {
    if (loglen) log[0] = 0;
    if (!LittleFS.begin(true, kFsRoot, 8, "appfs")) {
        snprintf(log, loglen, "LittleFS mount failed");
        return false;
    }
    desk::repoInitDirs(kFsRoot);
    desk::repoRecover(kFsRoot, log, loglen);
    return true;
}

uint64_t fsTotal() { return LittleFS.totalBytes(); }
uint64_t fsUsed() { return LittleFS.usedBytes(); }
uint64_t fsFree() {
    const uint64_t t = fsTotal(), u = fsUsed();
    return t > u ? t - u : 0;
}

bool fsFormat() {
    // Select the explicit partition even when formatting before the first mount.
    LittleFS.begin(false, kFsRoot, 8, "appfs");
    LittleFS.end();
    const bool ok = LittleFS.format();
    const bool mounted = LittleFS.begin(false, kFsRoot, 8, "appfs");
    const bool dirs = mounted && desk::repoInitDirs(kFsRoot);
    return ok && mounted && dirs;
}

// ---------------------------------------------------------------- boot guard

namespace {
constexpr uint32_t kMagic = 0xDE5C0B01;
struct RtcState {
    uint32_t magic;
    uint8_t streak;
    uint8_t app_running;
    char app[41];
    uint32_t check;
};
RTC_NOINIT_ATTR RtcState s_rtc;
BootInfo s_info;

uint32_t sum(const RtcState &r) {
    uint32_t c = 0x1234567;
    const uint8_t *p = reinterpret_cast<const uint8_t *>(&r);
    for (size_t i = 0; i < offsetof(RtcState, check); ++i) c = c * 31 + p[i];
    return c;
}
void seal() { s_rtc.check = sum(s_rtc); }

struct CrashTable {
    struct E {
        char id[41];
        uint8_t count;
    } e[8];
};

const char *reasonName(esp_reset_reason_t r) {
    switch (r) {
        case ESP_RST_POWERON: return "power-on";
        case ESP_RST_EXT: return "external";
        case ESP_RST_SW: return "software";
        case ESP_RST_PANIC: return "panic";
        case ESP_RST_INT_WDT: return "interrupt watchdog";
        case ESP_RST_TASK_WDT: return "task watchdog";
        case ESP_RST_WDT: return "watchdog";
        case ESP_RST_DEEPSLEEP: return "deep sleep";
        case ESP_RST_BROWNOUT: return "brownout";
        case ESP_RST_USB: return "usb";
        default: return "other";
    }
}

void bumpCrash(const char *id) {
    CrashTable t;
    if (!nvsGetBlob("crashes", &t, sizeof(t))) memset(&t, 0, sizeof(t));
    int slot = -1, empty = -1;
    for (int i = 0; i < 8; ++i) {
        if (t.e[i].id[0] && strcmp(t.e[i].id, id) == 0) slot = i;
        if (!t.e[i].id[0] && empty < 0) empty = i;
    }
    if (slot < 0) slot = empty >= 0 ? empty : 7;
    if (strcmp(t.e[slot].id, id) != 0) {
        memset(&t.e[slot], 0, sizeof(t.e[slot]));
        strncpy(t.e[slot].id, id, 40);
    }
    if (t.e[slot].count < 255) ++t.e[slot].count;
    nvsPutBlob("crashes", &t, sizeof(t));
}
}  // namespace

void bootGuardBegin(bool force_safe) {
    memset(&s_info, 0, sizeof(s_info));
    const esp_reset_reason_t r = esp_reset_reason();
    s_info.reason = (int)r;
    s_info.reason_name = reasonName(r);
    s_info.abnormal = r == ESP_RST_PANIC || r == ESP_RST_INT_WDT || r == ESP_RST_TASK_WDT || r == ESP_RST_WDT;
    const bool valid = s_rtc.magic == kMagic && s_rtc.check == sum(s_rtc);
    s_info.power_on = !valid;
    if (!valid) memset(&s_rtc, 0, sizeof(s_rtc));
    s_rtc.magic = kMagic;
    if (s_info.abnormal) {
        s_rtc.streak = s_rtc.streak < 250 ? s_rtc.streak + 1 : 250;
        if (s_rtc.app_running && s_rtc.app[0]) {
            memcpy(s_info.crashed_app, s_rtc.app, sizeof(s_info.crashed_app));
            s_info.crashed_app[40] = 0;
            bumpCrash(s_info.crashed_app);
        }
    } else {
        s_rtc.streak = 0;
    }
    s_info.abnormal_streak = s_rtc.streak;
    s_info.safe_mode = force_safe || s_rtc.streak >= 3;
    s_rtc.app_running = 0;  // never resume an app automatically
    s_rtc.app[0] = 0;
    seal();
}

const BootInfo &bootInfo() { return s_info; }

void bootGuardAppStarted(const char *id) {
    s_rtc.app_running = 1;
    strncpy(s_rtc.app, id, 40);
    s_rtc.app[40] = 0;
    seal();
}

void bootGuardAppStopped() {
    s_rtc.app_running = 0;
    seal();
}

void bootGuardHealthy() {
    if (s_rtc.streak) {
        s_rtc.streak = 0;
        seal();
    }
}

uint8_t appCrashCount(const char *id) {
    CrashTable t;
    if (!nvsGetBlob("crashes", &t, sizeof(t))) return 0;
    for (auto &e : t.e)
        if (e.id[0] && strcmp(e.id, id) == 0) return e.count;
    return 0;
}

void appCrashClear(const char *id) {
    CrashTable t;
    if (!nvsGetBlob("crashes", &t, sizeof(t))) return;
    for (auto &e : t.e)
        if (e.id[0] && strcmp(e.id, id) == 0) memset(&e, 0, sizeof(e));
    nvsPutBlob("crashes", &t, sizeof(t));
}

}  // namespace sys
