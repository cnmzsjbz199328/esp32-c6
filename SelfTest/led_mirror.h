// led_mirror.h -- the 8 x WS2812B ring mirrors the on-screen status ring.
#pragma once
#include <stdint.h>

#include "st_model.h"

namespace led {

// Bench check V5 (2026-12-06): with the screen upright, LED 0 sits at
// 9 o'clock and the index grows clockwise. UI slot k is drawn at 12 o'clock
// + 45 deg * k, so the LED at slot k's position is (k + 2) % 8.
constexpr uint8_t kLedForSlot[8] = {2, 3, 4, 5, 6, 7, 0, 1};

enum class Mode : uint8_t { Status, Chase, Red, Green, Blue, kCount };

void begin();
void sweep_selftest();        // blocking (~1.5 s): one-by-one white, then R/G/B floods
void set_mode(Mode m);
Mode mode();
const char *mode_name(Mode m);
void next_mode();
// Call every loop: draws the current mode, rate-limited, shows only on change.
void update(const st::Model &m, uint32_t now_ms);
// Full-brightness 24-bit colour the LED at ring slot k shows right now
// (0 = off), for the on-screen mirror on the LED card.
uint32_t slot_rgb(const st::Model &m, int slot, uint32_t now_ms);

}  // namespace led
