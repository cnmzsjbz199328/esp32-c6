#include "timer.h"
#include <Arduino.h>
#include <esp_attr.h>
#include <esp_rtc_time.h>
#include <esp_system.h>
#include <esp_timer.h>
#include <stddef.h>
#include <string.h>
#include "settings.h"
#include "../ui/screens.h"
#include "../hal/leds.h"

namespace sys {
namespace {
desk::Timer model;
bool unknown = false, alarm_shown = false;
uint64_t last_checkpoint = 0;
// Plain POD with no initializer: startup must not overwrite retained RTC data.
struct Record {
    uint32_t magic;
    uint32_t checksum;
    uint64_t rtc_us;
    desk::Timer::Snapshot snapshot;
    uint8_t flags;
};
RTC_NOINIT_ATTR Record retained;
constexpr uint32_t magic = 0x54494d32;
uint32_t checksum(const Record &r) {
    uint32_t h = 2166136261u;
    auto add = [&h](uint64_t value, unsigned bytes) {
        for (unsigned i = 0; i < bytes; ++i) { h = (h ^ (uint8_t)value) * 16777619u; value >>= 8; }
    };
    add(r.rtc_us, 8); add(r.snapshot.remaining_us, 8); add(r.snapshot.completed, 4);
    add(r.snapshot.phase, 1); add(r.snapshot.state, 1); add(r.flags, 1);
    return h;
}
uint64_t nowUs() { return esp_timer_get_time(); }
void configure() {
    auto s = settingsGet();
    model.config = {(uint32_t)s.countdown_s, (uint32_t)s.focus_min * 60,
        (uint32_t)s.short_min * 60, (uint32_t)s.long_min * 60, s.cycle_len, s.auto_next};
}
Record capture() {
    Record r = {};
    r.magic = magic; r.rtc_us = esp_rtc_get_time_us(); r.snapshot = model.snapshot(nowUs()); r.flags = unknown ? 1 : 0;
    r.checksum = checksum(r); return r;
}
bool valid(const Record &r) { return r.magic == magic && r.checksum == checksum(r); }
void checkpoint() {
    retained = capture();
    if (!nvsPutBlob("timer", &retained, sizeof(retained))) Serial.println("[TIMER] checkpoint failed");
    last_checkpoint = nowUs();
}
const char *phaseName() {
    switch (model.phase()) {
        case desk::Timer::Phase::Focus: return "focus";
        case desk::Timer::Phase::ShortBreak: return "short_break";
        case desk::Timer::Phase::LongBreak: return "long_break";
        default: return "countdown";
    }
}
void alarm() {
    const bool first = !alarm_shown;
    alarm_shown = true;
    Serial.printf("[TIMER] due mono_us=%llu phase=%s\n", (unsigned long long)nowUs(), phaseName());
    if (first) {
        hal::ledFx(hal::LED_ALERT, {desk::Fx::Alert, desk::kLedAlert, desk::kLvlMax, 0, 0, 0, 0, millis()});
        ui::showTimerAlarm();
    }
    if (model.phase() != desk::Timer::Phase::Countdown && model.config.auto_next)
        model.acknowledge(nowUs());
    checkpoint();
}
}
void timerInvalidateRetention() { retained.magic = 0; }
void timerBegin() {
    configure();
    Record r = retained;
    const auto reason = esp_reset_reason();
    const uint64_t rtc = esp_rtc_get_time_us();
    const bool soft = reason != ESP_RST_POWERON && reason != ESP_RST_BROWNOUT && reason != ESP_RST_UNKNOWN;
    bool restored = soft && valid(r) && rtc >= r.rtc_us &&
        model.restore(r.snapshot, nowUs(), rtc - r.rtc_us, true);
    const bool from_rtc = restored;
    if (restored) unknown = r.flags & 1;
    if (!restored) {
        r = {};
        if (nvsGetBlob("timer", &r, sizeof(r)) && valid(r)) {
            restored = model.restore(r.snapshot, nowUs(), 0, false);
            unknown = restored && ((r.flags & 1) || r.snapshot.state == (uint8_t)desk::Timer::State::Running);
        }
    }
    if (!restored) model.select(false);
    Serial.printf("[TIMER] restore=%s unknown=%d left_us=%llu\n", restored ? (from_rtc ? "rtc" : "nvs-paused") : "none",
        unknown, (unsigned long long)model.remaining(nowUs()));
    last_checkpoint = nowUs();
    retained = capture();
}
void timerSettingsChanged() { configure(); }
void timerLoop() {
    const uint64_t now = nowUs();
    const bool due = model.tick(now);
    if (due || (model.state() == desk::Timer::State::Alarm && !alarm_shown)) alarm();
    retained = capture();
    if (model.state() == desk::Timer::State::Running && now - last_checkpoint >= 60000000) checkpoint();
    hal::ledActive(hal::LED_ALERT, alarm_shown);
}
bool timerActionValid(const char *a) {
    return a && (!strcmp(a,"start") || !strcmp(a,"pause") || !strcmp(a,"resume") ||
        !strcmp(a,"cancel") || !strcmp(a,"ack") || !strcmp(a,"countdown") || !strcmp(a,"pomodoro"));
}
void timerCommand(const char *a) {
    if (!timerActionValid(a)) return;
    configure();
    uint64_t now = nowUs();
    if (model.tick(now)) { alarm(); now = nowUs(); }
    if (!strcmp(a,"ack")) {
        model.acknowledge(now); alarm_shown = false;
    } else if (!strcmp(a,"cancel")) {
        model.cancel(); alarm_shown = false;
    } else if (!strcmp(a,"countdown") || !strcmp(a,"pomodoro")) {
        model.select(!strcmp(a,"pomodoro")); alarm_shown = false;
    } else if (!strcmp(a,"start") || (!strcmp(a,"pause") && model.state() == desk::Timer::State::Running) ||
               (!strcmp(a,"resume") && model.state() == desk::Timer::State::Paused)) {
        const bool was_alarm = model.state() == desk::Timer::State::Alarm;
        model.toggle(now);
        if (was_alarm) alarm_shown = false;
    }
    unknown = false;
    checkpoint(); ui::dirty();
    Serial.printf("[TIMER] action=%s mono_us=%llu left_us=%llu\n", a, (unsigned long long)now,
        (unsigned long long)model.remaining(now));
}
const desk::Timer &timerModel() { return model; }
bool timerUnknownElapsed() { return unknown; }
bool timerAlert() { return alarm_shown; }
void timerStatus(char *out, unsigned cap) {
    static const char *states[] = {"idle", "running", "paused", "alarm"};
    snprintf(out, cap, "{\"state\":\"%s\",\"phase\":\"%s\",\"remaining_ms\":%llu,\"completed\":%u,\"unknown_elapsed\":%s}",
        states[(unsigned)model.state()], phaseName(), (unsigned long long)(model.remaining(nowUs()) / 1000),
        (unsigned)model.completed(), unknown ? "true" : "false");
}
}  // namespace sys
