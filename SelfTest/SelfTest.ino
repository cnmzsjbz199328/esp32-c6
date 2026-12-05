// SelfTest.ino -- basic hardware bring-up test for Waveshare ESP32-C6-LCD-0.85.
//
// Not part of the official Waveshare Example/ tree. Test *design* (PASS/WARN/
// FAIL reporting, I2C bus scan, button idle-state check, LED sweep, SD mount
// attempt, button edge-monitor loop) is adapted from the ESP32-S3-LCD-0.85
// BSP's boards/lcd_085/selftest.cpp + interactive_test.cpp in the sibling
// esp32_test repo. Pin numbers and peripheral details are NOT shared between
// the two boards -- see pins.h for this board's own, separately sourced pin
// table and its [OK]/[REF]/[DOC] confidence tags. The Wi-Fi scan and the
// ES7210 check were added 2026-12-05 after a cross-check against the
// official schematic and docs. Also 2026-12-05 (user-approved fix O1): the
// LCD and SD card now share ONE SPI2 bus object instead of the SD test
// creating its own, which used to detach the LCD's pins (see spi_bus_begin).
//
// Board settings (Arduino IDE / arduino-cli), matching the official repo's
// Example/Arduino/ESP32-C6-LCD-0.85-Arduino-Setting.png:
//   esp32:esp32:esp32c6:CDCOnBoot=cdc,FlashSize=8M,PartitionScheme=default_8MB
// Requires (installed via Library Manager, NOT the bundled Example/Arduino/libraries/
// copies -- see esp32-c6/CLAUDE.md for why the bundled GFX lib doesn't compile):
//   GFX Library for Arduino, FastLED

#include <Arduino_GFX_Library.h>
#include <Wire.h>
#include <SPI.h>
#include <SD.h>
#include <FastLED.h>
#include <WiFi.h>

#include "pins.h"

// ---- LCD --------------------------------------------------------------
// On the shared SPI2 bus with the SD card -- see spi_bus_begin() for the rules.
Arduino_DataBus *bus = new Arduino_HWSPI(PIN_LCD_DC, PIN_LCD_CS, PIN_SPI_SCLK, PIN_SPI_MOSI, PIN_SPI_MISO,
                                         &SPI, true /* shared bus: transaction per write */);
Arduino_GFX *gfx = new Arduino_ST7735(bus, PIN_LCD_RST, 0 /* rotation */, true /* IPS */,
                                      LCD_W, LCD_H, 2 /* col offset */, 3 /* row offset */);

// ---- LED ----------------------------------------------------------------
static CRGB s_leds[RGB_LED_COUNT];

// ---- selftest report bookkeeping ----------------------------------------
enum Status { S_PASS, S_WARN, S_FAIL, S_INFO };
static int s_pass = 0, s_warn = 0, s_fail = 0;
static int s_report_y = 0;

static const char *status_str(Status s) {
    switch (s) {
        case S_PASS: return "PASS";
        case S_WARN: return "WARN";
        case S_FAIL: return "FAIL";
        default:     return "INFO";
    }
}

static void report(Status s, const char *name, const char *fmt, ...) {
    char msg[96];
    va_list args;
    va_start(args, fmt);
    vsnprintf(msg, sizeof(msg), fmt, args);
    va_end(args);

    if (s == S_PASS) s_pass++;
    else if (s == S_WARN) s_warn++;
    else if (s == S_FAIL) s_fail++;

    Serial.printf("[%-4s] %-8s %s\n", status_str(s), name, msg);

    if (s_report_y < LCD_H - 8) {
        uint16_t color = (s == S_PASS) ? RGB565_GREEN : (s == S_WARN) ? RGB565_YELLOW
                        : (s == S_FAIL) ? RGB565_RED : RGB565_LIGHTGREY;
        gfx->setCursor(0, s_report_y);
        gfx->setTextColor(color);
        gfx->printf("%-4s %.11s", status_str(s), name);
        s_report_y += 8;
    }
}

// ---- individual tests -----------------------------------------------------

static void test_display(void) {
    const bool ok = (gfx->width() == LCD_W && gfx->height() == LCD_H);
    report(ok ? S_PASS : S_FAIL, "LCD", "%dx%d", gfx->width(), gfx->height());
}

static void test_i2c(void) {
    Wire.begin(PIN_I2C_SDA, PIN_I2C_SCL, I2C_FREQ);
    int found = 0;
    bool es8311 = false, es7210 = false;
    char list[64] = {0};
    size_t used = 0;

    for (uint8_t addr = 0x08; addr < 0x78; addr++) {
        Wire.beginTransmission(addr);
        if (Wire.endTransmission() != 0) continue;
        found++;
        if (addr == ES8311_ADDR) es8311 = true;
        if (addr == ES7210_ADDR) es7210 = true;
        if (used < sizeof(list) - 6) used += snprintf(list + used, sizeof(list) - used, "%02X ", addr);
    }

    // Both audio chips sit on this bus: ES8311 = speaker DAC, ES7210 = the
    // only mic capture path (see pins.h). Either one missing breaks audio.
    if (found == 0) {
        report(S_FAIL, "I2C", "no devices (SDA=%d SCL=%d)", PIN_I2C_SDA, PIN_I2C_SCL);
    } else if (es8311 && es7210) {
        report(S_PASS, "I2C", "%s(ES8311+ES7210 ok)", list);
    } else {
        report(S_WARN, "I2C", "%s(%s%s missing)", list,
               es8311 ? "" : "ES8311@0x18 ", es7210 ? "" : "ES7210@0x40");
    }
}

static void test_buttons_idle(void) {
    pinMode(PIN_BTN_BOOT, INPUT_PULLUP);
    pinMode(PIN_BTN_PLUS, INPUT_PULLUP);
    delay(5); // let pull-ups settle
    const int b = digitalRead(PIN_BTN_BOOT);
    const int p = digitalRead(PIN_BTN_PLUS);
    // Active-low: idle should read HIGH. A LOW here means either the button
    // is physically held down right now, or the pin/pullup assumption is wrong.
    report((b && p) ? S_PASS : S_WARN, "Btn", "idle BOOT=%d PLUS=%d", b, p);
}

static void test_led(void) {
    FastLED.addLeds<WS2812B, PIN_RGB_LED, GRB>(s_leds, RGB_LED_COUNT);
    FastLED.setBrightness(60);

    for (int i = 0; i < RGB_LED_COUNT; i++) {
        FastLED.clear();
        s_leds[i] = CRGB::White;
        FastLED.show();
        delay(80);
    }
    const CRGB order[3] = {CRGB::Red, CRGB::Green, CRGB::Blue};
    for (int c = 0; c < 3; c++) {
        for (int i = 0; i < RGB_LED_COUNT; i++) s_leds[i] = order[c];
        FastLED.show();
        delay(250);
    }
    FastLED.clear();
    FastLED.show();
    // Visual-only test: driver ran without crashing, actual color/order needs eyeballing.
    report(S_PASS, "LED", "%d x WS2812B swept, verify order visually", RGB_LED_COUNT);
}

// Pins and init frequency bench-confirmed 2026-08-24 (see pins.h): the
// official bsp_spi.h pins are correct as-declared, and 400kHz mounts where
// the Arduino SD library's 4MHz default fails.
//
// Mount reliability itself is UNRESOLVED and left as WARN, not FAIL: it
// mounted successfully once (correct pins, 400kHz, 32GB card) but then
// failed repeatedly afterward across both a soft reset and a full USB
// unplug/replug power cycle, with 5 retries each time. Root cause is not
// pinned down (card contact, card compatibility, and power-rail sequencing
// were all considered but not conclusively confirmed or ruled out).
//
// Do NOT spend more time debugging this interface unless the user
// explicitly asks -- further diagnosis needs hands-on hardware checks
// (try the card in a PC reader, try a different card) that aren't
// productive to keep iterating on blind from serial output alone.
//
// Bus: uses the shared global SPI started in spi_bus_begin() (fix O1,
// 2026-12-05). The mount logic itself -- 5 attempts at 400kHz -- is unchanged.
// SD.end() only unmounts; it does not stop the bus (core 3.3.11 sd_diskio).
static void test_sdcard(void) {
    const int kMaxAttempts = 5;
    for (int attempt = 1; attempt <= kMaxAttempts; attempt++) {
        if (SD.begin(PIN_SD_CS, SPI, PIN_SD_INIT_FREQ_HZ)) {
            const uint64_t mb = SD.cardSize() / (1024ULL * 1024ULL);
            report(S_PASS, "SD", "%llu MB @ %luHz (attempt %d/%d)",
                   mb, (unsigned long)PIN_SD_INIT_FREQ_HZ, attempt, kMaxAttempts);
            SD.end();
            return;
        }
        SD.end();
        delay(150);
    }
    report(S_WARN, "SD", "mount failed after %d attempts @ %luHz (SCLK=%d MOSI=%d MISO=%d CS=%d) -- "
                        "unresolved flakiness, not a known pin/code bug, see comment above",
           kMaxAttempts, (unsigned long)PIN_SD_INIT_FREQ_HZ, PIN_SD_SCLK, PIN_SD_MOSI, PIN_SD_MISO, PIN_SD_CS);
}

// Radio liveness: one 2.4GHz scan exercises the RF front end + chip antenna
// that Wi-Fi 6, BLE 5 and 802.15.4 all share on the C6. A scan error is a
// FAIL; zero networks is only a WARN, since the room may have none in range.
static void test_wifi(void) {
    WiFi.mode(WIFI_STA);
    WiFi.disconnect();
    const int n = WiFi.scanNetworks();
    if (n < 0) {
        report(S_FAIL, "WiFi", "scan error %d", n);
    } else if (n == 0) {
        report(S_WARN, "WiFi", "scan ok, 0 networks seen");
    } else {
        int best = -127;
        for (int i = 0; i < n; i++) best = max(best, (int)WiFi.RSSI(i));
        report(S_PASS, "WiFi", "%d networks, best %d dBm", n, best);
    }
    WiFi.scanDelete();
    WiFi.mode(WIFI_OFF);
}

static void test_battery(void) {
    const int raw = analogRead(PIN_BAT_ADC);
    // No bench-calibrated mV ratio for this board yet -- report raw ADC only.
    report(S_INFO, "Bat", "raw ADC=%d (no calibrated ratio yet)", raw);
}

static void test_backlight(void) {
    pinMode(PIN_LCD_BL, OUTPUT);
    digitalWrite(PIN_LCD_BL, HIGH);
    report(S_PASS, "BL", "GPIO%d driven HIGH, verify screen is lit", PIN_LCD_BL);
}

// ---- interactive loop: live button edge monitor + LED heartbeat -----------

static void poll_buttons(void) {
    static bool boot_prev = false, plus_prev = false;
    static uint32_t last = 0;
    if (millis() - last < 20) return;
    last = millis();

    const bool boot_now = digitalRead(PIN_BTN_BOOT) == LOW;
    const bool plus_now = digitalRead(PIN_BTN_PLUS) == LOW;
    if (boot_now != boot_prev) {
        boot_prev = boot_now;
        Serial.printf("Btn BOOT %s\n", boot_now ? "DOWN" : "UP");
    }
    if (plus_now != plus_prev) {
        plus_prev = plus_now;
        Serial.printf("Btn PLUS %s\n", plus_now ? "DOWN" : "UP");
    }
}

// ---- SPI2: one bus, two devices -------------------------------------------
// The C6 has a single general-purpose SPI controller (SPI2/FSPI). The LCD
// and the SD card are two devices on it with their own CS lines, as in the
// official BSP (bsp_spi.c inits the bus once, then both attach). So:
//   - the bus is started ONCE, here, with MISO=16 for the SD card;
//   - the LCD driver and SD.begin() both use the global SPI object. Their own
//     SPI.begin() calls return early once the bus is up (core 3.3.11);
//   - Arduino_HWSPI is in shared mode, so every LCD write runs inside its own
//     beginTransaction(), and the SD card's 400kHz doesn't stick to the LCD;
//   - nothing may call SPI.end() or create a second SPIClass on FSPI. Its
//     end() / destructor detaches GPIO1/2/16 and the LCD stops updating (the
//     bug this replaced: test_sdcard() used a local SPIClass).
// (Defined down here, not next to the LCD globals, because Arduino inserts
// its auto-generated prototypes above the first function definition, and
// those need `enum Status` to be declared already.)
static void spi_bus_begin(void) {
    // Deselect both devices before the first clock edge reaches the bus.
    pinMode(PIN_LCD_CS, OUTPUT);
    digitalWrite(PIN_LCD_CS, HIGH);
    pinMode(PIN_SD_CS, OUTPUT);
    digitalWrite(PIN_SD_CS, HIGH);
    if (!SPI.begin(PIN_SPI_SCLK, PIN_SPI_MISO, PIN_SPI_MOSI)) {
        Serial.println("SPI.begin() failed -- LCD and SD will not work");
    }
}

void setup(void) {
    Serial.begin(115200);
    delay(300);
    Serial.println("\n=== ESP32-C6-LCD-0.85 SelfTest ===");

    spi_bus_begin(); // before gfx->begin(): the bus must come up with MISO=16
    if (!gfx->begin()) {
        Serial.println("gfx->begin() failed!");
    }
    gfx->fillScreen(RGB565_BLACK);
    gfx->setTextSize(1);

    test_display();
    test_backlight();
    test_i2c();
    test_buttons_idle();
    test_sdcard();
    test_wifi();
    test_battery();
    test_led(); // last: takes ~1.5s and repaints nothing on-screen while running

    Serial.printf("\n=== Summary: %d PASS, %d WARN, %d FAIL ===\n", s_pass, s_warn, s_fail);
    gfx->setCursor(0, LCD_H - 8);
    gfx->setTextColor(RGB565_WHITE);
    gfx->printf("%dP %dW %dF", s_pass, s_warn, s_fail);
}

void loop(void) {
    poll_buttons();
}
