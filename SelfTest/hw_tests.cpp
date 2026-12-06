// hw_tests.cpp -- see hw_tests.h. Test logic carried over from the earlier
// single-file SelfTest.ino (2026-12-05, O1); what changed for the UI:
//   - results also land in g_data for the renderer;
//   - Wi-Fi scans asynchronously;
//   - backlight runs on LEDC PWM (V6) instead of a plain HIGH;
//   - LCD and LED report INFO, not PASS: firmware cannot see the panel or the
//     LEDs, so a person checks them on their detail cards (decision D4 in
//     docs/02_UI_REDESIGN_PLAN.md; replaces the old width()==128 check, O2).
// The serial line format "[PASS] Name     message" is unchanged.
#include "hw_tests.h"

#include <Arduino.h>
#include <SD.h>
#include <SPI.h>
#include <WiFi.h>
#include <Wire.h>

#include "led_mirror.h"
#include "pins.h"

namespace hw {

Data g_data;

static const char *const kUiNames[st::kSlots] = {"LCD", "Light", "Audio", "Keys", "SD", "Wi-Fi", "Batt", "LED"};
// Serial names stay as they were, so logs compare line by line with the
// af04486 / 2026-12-06 baselines.
static const char *const kSerialNames[st::kSlots] = {"LCD", "BL", "I2C", "Btn", "SD", "WiFi", "Bat", "LED"};

const char *ui_name(int slot) { return (slot >= 0 && slot < st::kSlots) ? kUiNames[slot] : "?"; }

static const char *status_tag(st::Status s) {
    switch (s) {
        case st::Status::Pass: return "PASS";
        case st::Status::Warn: return "WARN";
        case st::Status::Fail: return "FAIL";
        case st::Status::Info: return "INFO";
        default: return "----";
    }
}

static st::Status report(int slot, st::Status s, const char *metric, const char *fmt, ...) {
    char msg[192];
    va_list args;
    va_start(args, fmt);
    vsnprintf(msg, sizeof(msg), fmt, args);
    va_end(args);
    g_data.r[slot].status = s;
    snprintf(g_data.r[slot].metric, sizeof(g_data.r[slot].metric), "%s", metric);
    Serial.printf("[%-4s] %-8s %s\n", status_tag(s), kSerialNames[slot], msg);
    return s;
}

void reset_data() {
    const bool bl_pwm = g_data.bl_pwm;
    const int bl_percent = g_data.bl_percent;
    g_data = Data{};
    g_data.bl_pwm = bl_pwm;
    g_data.bl_percent = bl_percent;
    g_data.wifi_count = -1;
    for (int i = 0; i < st::kSlots; i++) g_data.r[i].status = st::Status::Pending;
}

// ---- SPI2: one bus, two devices (fix O1, bench-confirmed by V3) ---------------
// The C6 has a single general-purpose SPI controller. The LCD and the SD card
// are two devices on it, as in the official BSP (bsp_spi.c). The bus starts
// once here with MISO=16; the LCD driver and SD.begin() both use the global
// SPI object; nothing may call SPI.end() or create a second SPIClass on FSPI
// (its destructor detaches GPIO1/2/16 and the LCD stops updating).
void spi_bus_begin() {
    pinMode(PIN_LCD_CS, OUTPUT);
    digitalWrite(PIN_LCD_CS, HIGH);
    pinMode(PIN_SD_CS, OUTPUT);
    digitalWrite(PIN_SD_CS, HIGH);
    if (!SPI.begin(PIN_SPI_SCLK, PIN_SPI_MISO, PIN_SPI_MOSI)) {
        Serial.println("SPI.begin() failed -- LCD and SD will not work");
    }
}

// ---- backlight ---------------------------------------------------------------------
static constexpr uint32_t kBlFreqHz = 5000;
static constexpr uint8_t kBlResBits = 10;

bool backlight_begin() {
    g_data.bl_pwm = ledcAttach(PIN_LCD_BL, kBlFreqHz, kBlResBits);
    if (!g_data.bl_pwm) {  // fall back to a plain HIGH so the screen is still lit
        pinMode(PIN_LCD_BL, OUTPUT);
        digitalWrite(PIN_LCD_BL, HIGH);
    }
    backlight_set(100);
    return g_data.bl_pwm;
}

void backlight_set(int percent) {
    percent = constrain(percent, 0, 100);
    g_data.bl_percent = percent;
    if (!g_data.bl_pwm) return;
    const uint32_t max_duty = (1u << kBlResBits) - 1;
    ledcWrite(PIN_LCD_BL, (uint32_t)percent * max_duty / 100);
}

// ---- the tests ---------------------------------------------------------------------

st::Status test_lcd(bool gfx_ok, bool canvas_ok, uint32_t spi_hz) {
    if (!gfx_ok) return report(kLcd, st::Status::Fail, "init fail", "gfx->begin() failed");
    return report(kLcd, st::Status::Info, "look", "%dx%d ST7735 @%lu MHz, offsets 2/3, canvas %s -- "
                  "panel not self-checkable, verify the pattern on the LCD card",
                  LCD_W, LCD_H, (unsigned long)(spi_hz / 1000000), canvas_ok ? "ok" : "MISSING");
}

st::Status test_light() {
    if (!g_data.bl_pwm) return report(kLight, st::Status::Fail, "no PWM", "ledcAttach(GPIO%d) failed, plain HIGH", PIN_LCD_BL);
    return report(kLight, st::Status::Pass, "PWM 5k", "GPIO%d LEDC %lu Hz %u-bit, %d%%, verify levels on the Light card",
                  PIN_LCD_BL, (unsigned long)kBlFreqHz, kBlResBits, g_data.bl_percent);
}

st::Status test_audio() {
    Wire.begin(PIN_I2C_SDA, PIN_I2C_SCL, I2C_FREQ);
    char list[40] = {0};
    size_t used = 0;
    g_data.i2c_n = 0;
    g_data.es8311 = g_data.es7210 = false;
    for (uint8_t addr = 0x08; addr < 0x78; addr++) {
        Wire.beginTransmission(addr);
        if (Wire.endTransmission() != 0) continue;
        if (g_data.i2c_n < sizeof(g_data.i2c_addr)) g_data.i2c_addr[g_data.i2c_n] = addr;
        g_data.i2c_n++;
        if (addr == ES8311_ADDR) g_data.es8311 = true;
        if (addr == ES7210_ADDR) g_data.es7210 = true;
        if (used < sizeof(list) - 4) used += snprintf(list + used, sizeof(list) - used, "%02X ", addr);
    }
    // Both audio chips sit on this bus: ES8311 = speaker DAC, ES7210 = the
    // only mic capture path (see pins.h). Either one missing breaks audio.
    if (g_data.i2c_n == 0) {
        return report(kAudio, st::Status::Fail, "no I2C", "no devices (SDA=%d SCL=%d)", PIN_I2C_SDA, PIN_I2C_SCL);
    }
    if (g_data.es8311 && g_data.es7210) {
        return report(kAudio, st::Status::Pass, "18 + 40", "%s(ES8311+ES7210 ok)", list);
    }
    return report(kAudio, st::Status::Warn, g_data.es8311 ? "no 0x40" : "no 0x18", "%s(%s%s missing)", list,
                  g_data.es8311 ? "" : "ES8311@0x18 ", g_data.es7210 ? "" : "ES7210@0x40");
}

st::Status test_keys() {
    pinMode(PIN_BTN_BOOT, INPUT_PULLUP);
    pinMode(PIN_BTN_PLUS, INPUT_PULLUP);
    delay(5);  // let the pull-ups settle
    g_data.boot_idle_high = digitalRead(PIN_BTN_BOOT);
    g_data.plus_idle_high = digitalRead(PIN_BTN_PLUS);
    const bool ok = g_data.boot_idle_high && g_data.plus_idle_high;
    // Active-low: idle reads HIGH. LOW means held right now, or a wiring fault.
    return report(kKeys, ok ? st::Status::Pass : st::Status::Warn, ok ? "idle ok" : "held?",
                  "idle BOOT=%d PLUS=%d", g_data.boot_idle_high, g_data.plus_idle_high);
}

// Pins and the 400 kHz init frequency are bench-confirmed (2026-08-24). Mount
// reliability itself is UNRESOLVED and stays WARN, not FAIL. Do NOT debug
// this interface further unless the user explicitly asks (see pins.h).
// The mount logic -- 5 attempts at 400 kHz on the shared SPI -- is unchanged.
st::Status test_sd() {
    g_data.sd_tries = 0;
    g_data.sd_ok_try = 0;
    for (int attempt = 1; attempt <= kSdAttempts; attempt++) {
        g_data.sd_tries = attempt;
        if (SD.begin(PIN_SD_CS, SPI, PIN_SD_INIT_FREQ_HZ)) {
            g_data.sd_ok_try = attempt;
            g_data.sd_mb = (uint32_t)(SD.cardSize() / (1024ULL * 1024ULL));
            SD.end();
            char metric[12];
            snprintf(metric, sizeof(metric), "%lu MB", (unsigned long)g_data.sd_mb);
            return report(kSd, st::Status::Pass, metric, "%lu MB @ %luHz (attempt %d/%d)", (unsigned long)g_data.sd_mb,
                          (unsigned long)PIN_SD_INIT_FREQ_HZ, attempt, kSdAttempts);
        }
        SD.end();
        delay(150);
    }
    return report(kSd, st::Status::Warn, "0/5 mount",
                  "mount failed after %d attempts @ %luHz (SCLK=%d MOSI=%d MISO=%d CS=%d) -- "
                  "unresolved flakiness, not a known pin/code bug, see comment above",
                  kSdAttempts, (unsigned long)PIN_SD_INIT_FREQ_HZ, PIN_SD_SCLK, PIN_SD_MOSI, PIN_SD_MISO, PIN_SD_CS);
}

// Radio liveness: one 2.4 GHz scan exercises the RF front end + chip antenna
// that Wi-Fi 6, BLE 5 and 802.15.4 share. Scan error = FAIL; zero networks
// is only WARN, since the room may have none in range.
static constexpr uint32_t kWifiTimeoutMs = 12000;

bool wifi_scan_start() {
    g_data.wifi_count = -1;
    g_data.wifi_bars = 0;
    WiFi.mode(WIFI_STA);
    WiFi.disconnect();
    const int16_t r = WiFi.scanNetworks(true /* async */);
    return r == WIFI_SCAN_RUNNING;
}

static void wifi_off() {
    WiFi.scanDelete();
    WiFi.mode(WIFI_OFF);
}

bool wifi_scan_poll(st::Status *out, uint32_t elapsed_ms) {
    const int16_t n = WiFi.scanComplete();
    if (n == WIFI_SCAN_RUNNING) {
        if (elapsed_ms < kWifiTimeoutMs) return false;
        wifi_off();
        *out = report(kWifi, st::Status::Fail, "timeout", "scan did not finish in %lu ms", (unsigned long)kWifiTimeoutMs);
        return true;
    }
    if (n < 0) {
        wifi_off();
        *out = report(kWifi, st::Status::Fail, "scan err", "scan error %d", n);
        return true;
    }
    g_data.wifi_count = n;
    if (n == 0) {
        wifi_off();
        *out = report(kWifi, st::Status::Warn, "0 APs", "scan ok, 0 networks seen");
        return true;
    }
    // Keep the strongest kWifiBars RSSI values, strongest first.
    int8_t best[kWifiBars];
    uint8_t k = 0;
    for (int i = 0; i < n; i++) {
        const int8_t v = (int8_t)WiFi.RSSI(i);
        if (k < kWifiBars) best[k++] = v;
        else if (v > best[k - 1]) best[k - 1] = v;
        for (int j = k - 1; j > 0 && best[j] > best[j - 1]; j--) {
            const int8_t t = best[j];
            best[j] = best[j - 1];
            best[j - 1] = t;
        }
    }
    memcpy(g_data.wifi_rssi, best, k);
    g_data.wifi_bars = k;
    g_data.wifi_best = best[0];
    wifi_off();
    char metric[12];
    snprintf(metric, sizeof(metric), "%d APs", n);
    *out = report(kWifi, st::Status::Pass, metric, "%d networks, best %d dBm", n, g_data.wifi_best);
    return true;
}

st::Status test_battery() {
    g_data.bat_raw = analogRead(PIN_BAT_ADC);
    char metric[12];
    snprintf(metric, sizeof(metric), "raw %d", g_data.bat_raw);
    // No bench-calibrated mV ratio for this board -- raw ADC only, by decision.
    return report(kBatt, st::Status::Info, metric, "raw ADC=%d (no calibrated ratio yet)", g_data.bat_raw);
}

int battery_sample() { return analogRead(PIN_BAT_ADC); }

st::Status test_led() {
    led::sweep_selftest();
    return report(kLed, st::Status::Info, "look", "%d x WS2812B swept (driver has no feedback), "
                  "verify order/colour on the LED card", RGB_LED_COUNT);
}

void print_summary() {
    int pass = 0, warn = 0, fail = 0;
    for (int i = 0; i < st::kSlots; i++) {
        pass += g_data.r[i].status == st::Status::Pass;
        warn += g_data.r[i].status == st::Status::Warn;
        fail += g_data.r[i].status == st::Status::Fail;
    }
    Serial.printf("\n=== Summary: %d PASS, %d WARN, %d FAIL ===\n", pass, warn, fail);
}

}  // namespace hw
