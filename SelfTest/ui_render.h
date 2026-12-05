// ui_render.h -- draws the SelfTest pages from a read-only snapshot
// (st::Model + hw::Data). Owns the 32 KB full-frame canvas.
#pragma once
#include <Arduino_GFX_Library.h>

#include "hw_tests.h"
#include "st_model.h"

namespace ui {

// Per-card UI state that only the renderer and the card actions touch (P2).
struct CardState {
    uint8_t lcd_pattern;        // LCD card: 0 = edges + bars, 1 = grey ramp, 2 = solid fills
    uint8_t light_level;        // Light card: index into {100, 50, 25, 0}
    bool keys_test;             // Keys card: test mode (keys only displayed)
    uint32_t keys_last_ms;      // Keys card: last activity, for the 5 s auto exit
    uint16_t boot_presses, plus_presses;
    uint16_t last_press_ms;     // duration of the most recent press
    bool boot_down, plus_down;  // live levels while in test mode
    bool sd_retrying;
    bool wifi_rescanning;
    int16_t bat_hist[60];       // Batt card: last 60 raw samples, 1 Hz
    uint8_t bat_n;
};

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
