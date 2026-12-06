#include "clock.h"

#include <Arduino.h>
#include <esp_attr.h>
#include <esp_sntp.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>

#include "settings.h"

namespace sys {

namespace {
constexpr int64_t kMinValid = 1767225600;  // 2026-01-01T00:00:00Z
volatile TimeSource s_src = TimeSource::None;
volatile int64_t s_last_sync = 0;
// Survives soft resets (the IDF keeps system time in RTC across them).
RTC_NOINIT_ATTR uint32_t s_rtc_magic;
RTC_NOINIT_ATTR uint8_t s_rtc_src;

void onSntp(struct timeval *tv) {
    s_src = TimeSource::Sntp;
    s_last_sync = tv->tv_sec;
    s_rtc_magic = 0xC10C4u;
    s_rtc_src = (uint8_t)TimeSource::Sntp;
    Serial.printf("[TIME] SNTP sync %lld\n", (long long)tv->tv_sec);
}
}  // namespace

void clockApplyTz(const char *tz) {
    setenv("TZ", tz && tz[0] ? tz : "UTC0", 1);
    tzset();
}

void clockBegin() {
    const Settings s = settingsGet();
    clockApplyTz(s.tz);
    time_t now = time(nullptr);
    if (s_rtc_magic == 0xC10C4u && now >= kMinValid) {
        s_src = TimeSource::Kept;
        Serial.printf("[TIME] kept across reset: %lld\n", (long long)now);
    } else {
        s_rtc_magic = 0;
        s_src = TimeSource::None;
    }
}

void clockStartSntp() {
    static bool started = false;
    if (started) return;
    started = true;
    sntp_set_time_sync_notification_cb(onSntp);
    const Settings s = settingsGet();
    configTzTime(s.tz, "pool.ntp.org", "time.google.com", "time.cloudflare.com");
}

bool clockSetEpochMs(int64_t ms, TimeSource src) {
    if (ms / 1000 < kMinValid || ms / 1000 > 4102444800LL) return false;
    struct timeval tv;
    tv.tv_sec = (time_t)(ms / 1000);
    tv.tv_usec = (suseconds_t)((ms % 1000) * 1000);
    if (settimeofday(&tv, nullptr) != 0) return false;
    s_src = src;
    s_last_sync = tv.tv_sec;
    s_rtc_magic = 0xC10C4u;
    s_rtc_src = (uint8_t)src;
    return true;
}

bool clockValid() { return s_src != TimeSource::None && time(nullptr) >= kMinValid; }
TimeSource clockSource() { return s_src; }

const char *clockSourceName() {
    switch (s_src) {
        case TimeSource::Sntp: return "ntp";
        case TimeSource::Phone: return "phone";
        case TimeSource::Kept: return "kept";
        default: return "none";
    }
}

int64_t clockLastSyncUnix() { return s_last_sync; }

bool clockLocal(struct tm *out) {
    if (!clockValid()) return false;
    const time_t now = time(nullptr);
    localtime_r(&now, out);
    return true;
}

int64_t clockUnix() { return clockValid() ? (int64_t)time(nullptr) : 0; }

}  // namespace sys
