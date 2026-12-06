// LED ring with priority layers. The highest active layer is shown:
// ALERT (timer finished) > SYSTEM (system screens) > APP (foreground app).
// Positions are UI slots (0 = 12 o'clock, clockwise); the mapping to the
// physical ring is DESK_LED_FOR_SLOT. Only the loop task calls these.
#pragma once

#include <stdint.h>

namespace hal {

enum LedLayer : uint8_t { LED_APP = 0, LED_SYSTEM = 1, LED_ALERT = 2, LED_LAYERS = 3 };

void ledsBegin();
void ledSet(LedLayer l, int slot, uint8_t r, uint8_t g, uint8_t b);
void ledFill(LedLayer l, uint8_t r, uint8_t g, uint8_t b);
void ledClear(LedLayer l);            // all off; layer stays active
void ledActive(LedLayer l, bool on);  // inactive layers are skipped
void ledsMax(uint8_t max);            // per-channel cap (system brightness setting)
void ledsShow();                      // push if anything changed (call every loop)

}  // namespace hal
