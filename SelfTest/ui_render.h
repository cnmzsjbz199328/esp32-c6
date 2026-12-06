// ui_render.h -- draws the SelfTest pages from a read-only snapshot
// (st::Model + hw::Data). Owns the 32 KB full-frame canvas.
#pragma once
#include <Arduino_GFX_Library.h>

#include "hw_tests.h"
#include "st_model.h"

namespace ui {

// Per-card UI state (P2). The app writes it, the renderer only reads it.
constexpr int kLcdPatterns = 3;    // 0 = edges + bars, 1 = grey ramp, 2 = full white
constexpr int kLightLevels = 4;    // {100, 50, 25, 0} %
constexpr int kBatHist = 60;       // Batt card: last 60 samples at 1 Hz
constexpr uint32_t kKeysTestIdleMs = 5000;    // after a press: 5 s idle exits (02 s.5.3)
constexpr uint32_t kKeysTestFirstMs = 10000;  // before the first press (D8: 3 of 4 tries timed out at 5 s)

struct CardState {
    uint8_t lcd_pattern;
    uint8_t light_level;
    bool keys_test;             // Keys card: keys only displayed, no navigation
    uint32_t keys_last_ms;      // last activity: auto exit after 10 s (no press yet) / 5 s (D8)
    uint16_t boot_presses, plus_presses;
    uint32_t last_press_ms;     // duration of the most recent press in test mode
    bool boot_down, plus_down;  // live levels while in test mode
    bool sd_retrying;
    uint16_t sd_retries;        // retries since the card was opened (visible result of PLUS)
    bool wifi_rescanning;
    int16_t bat_hist[kBatHist];
    uint8_t bat_n;
    // LED card mirror: what each ring slot's LED shows (24-bit, full
    // brightness, 0 = off) and the mode, copied from led_mirror by the app.
    uint32_t led_slot_rgb[st::kSlots];
    uint8_t led_mode, led_modes;
    const char *led_mode_name;
};

int light_percent(uint8_t level);

extern CardState g_card;

// Allocates the canvas (and the ring lookup table). Returns false when the
// canvas could not be allocated: the UI then draws straight to the panel and
// animations are off.
bool begin(Arduino_GFX *gfx);
bool has_canvas();
void render(const st::Model &m, const hw::Data &d, uint32_t now_ms);
uint32_t last_frame_us();      // render + flush time of the last frame
// Serial screenshot: "[SHOT] 128 128 RGB565LE 32768\n", the raw canvas, then
// "\n[SHOT] END\n". tools/serial_screenshot.py turns it into a PNG.
void screenshot(Print &out);

}  // namespace ui
