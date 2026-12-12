// Only loopTask owns LEDs. Slots: 0 = 12 o'clock, clockwise.
#pragma once
#include <stdint.h>
#include "../core/led_fx.h"
namespace hal {
enum LedLayer : uint8_t { LED_APP=0, LED_SYSTEM=1, LED_FEEDBACK=2, LED_ALERT=3, LED_LAYERS=4 };
void ledsBegin();
void ledSet(LedLayer l, int slot, uint8_t r, uint8_t g, uint8_t b);
void ledFill(LedLayer l, uint8_t r, uint8_t g, uint8_t b);
void ledClear(LedLayer l);
void ledReset(LedLayer l); // owner exit: clear Raw/base and cancel its one-shot flash
void ledActive(LedLayer l, bool on);
void ledFx(LedLayer l, const desk::FxSpec &spec);
void ledFlash(LedLayer l, const desk::FxSpec &spec);
void ledBootDone(uint32_t now_ms); // end the boot ring: FEEDBACK transparent, one dim flash
void ledsMax(uint8_t max);
void ledsDim(uint8_t num, uint8_t den);
void ledsShow(uint32_t now_ms);
struct LedReading {
    int8_t top; desk::Fx fx; desk::Rgb out[8];
    uint32_t last_us, max_us, count;
};
LedReading ledsRead(); // last rendered output, after dim and system brightness
void ledDebug(const desk::FxSpec &spec);
void ledDebugStop();
}
