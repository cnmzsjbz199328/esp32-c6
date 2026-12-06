// hw_tests.h -- the eight hardware tests. They measure and report (serial,
// plus a data snapshot for the UI); they never draw anything.
#pragma once
#include <stdint.h>

#include "st_model.h"

namespace hw {

// Ring slot order = test order (docs/02_UI_REDESIGN_PLAN.md section 4).
enum Slot : uint8_t { kLcd, kLight, kAudio, kKeys, kSd, kWifi, kBatt, kLed };

constexpr int kSdAttempts = 5;
constexpr int kWifiBars = 7;

struct Result {
    st::Status status;
    char metric[12];   // short value for the Overview centre: <= 9 chars fit (54 px); 11 max
};

struct Data {
    Result r[st::kSlots];
    // Audio (I2C)
    bool es8311, es7210;
    uint8_t i2c_n;
    uint8_t i2c_addr[8];
    // SD
    uint8_t sd_tries;               // attempts made in the last run
    uint8_t sd_ok_try;              // 1-based attempt that mounted, 0 = none
    uint32_t sd_mb;
    // Wi-Fi
    int16_t wifi_count;             // -1 = not run / failed
    int8_t wifi_best;
    uint8_t wifi_bars;
    int8_t wifi_rssi[kWifiBars];    // strongest first
    // Keys (idle state at test time)
    bool boot_idle_high, plus_idle_high;
    // Battery (raw ADC only -- no calibrated ratio, see README)
    int bat_raw;
    // Backlight
    bool bl_pwm;
    int bl_percent;
};

extern Data g_data;

const char *ui_name(int slot);      // short UI label: "LCD", "Light", ...

// Shared SPI2 bus (LCD + SD): started once, never SPI.end(), no second SPIClass.
void spi_bus_begin();
// Backlight on LEDC (V6: 5 kHz, 10 bit). Returns false if the PWM can't attach.
bool backlight_begin();
void backlight_set(int percent);

void reset_data();
st::Status test_lcd(bool gfx_ok, bool canvas_ok, uint32_t spi_hz);
st::Status test_light();
st::Status test_audio();
st::Status test_keys();
st::Status test_sd();
// Wi-Fi scan is asynchronous so the UI keeps animating: start, then poll.
bool wifi_scan_start();
bool wifi_scan_poll(st::Status *out, uint32_t elapsed_ms);  // true when finished
st::Status test_battery();
int battery_sample();               // raw ADC, no report (Batt card graph)
st::Status test_led();              // runs the LED sweep via led_mirror

void print_summary();

}  // namespace hw
