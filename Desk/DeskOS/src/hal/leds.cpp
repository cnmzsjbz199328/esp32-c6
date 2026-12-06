#include "leds.h"

#include <FastLED.h>
#include <string.h>

#include "board.h"

namespace hal {

namespace {
CRGB s_out[DESK_LED_COUNT];
uint8_t s_buf[LED_LAYERS][8][3];
bool s_active[LED_LAYERS] = {true, false, false};
uint8_t s_max = 96;
bool s_dirty = true;
}  // namespace

void ledsBegin() {
    FastLED.addLeds<WS2812B, DESK_LED_PIN, DESK_LED_ORDER>(s_out, DESK_LED_COUNT);
    FastLED.setBrightness(255);
    memset(s_buf, 0, sizeof(s_buf));
    FastLED.clear(true);
}

void ledSet(LedLayer l, int slot, uint8_t r, uint8_t g, uint8_t b) {
    if (l >= LED_LAYERS || slot < 0 || slot > 7) return;
    s_buf[l][slot][0] = r, s_buf[l][slot][1] = g, s_buf[l][slot][2] = b;
    s_dirty = true;
}

void ledFill(LedLayer l, uint8_t r, uint8_t g, uint8_t b) {
    for (int i = 0; i < 8; ++i) ledSet(l, i, r, g, b);
}

void ledClear(LedLayer l) {
    if (l >= LED_LAYERS) return;
    memset(s_buf[l], 0, sizeof(s_buf[l]));
    s_dirty = true;
}

void ledActive(LedLayer l, bool on) {
    if (l >= LED_LAYERS || s_active[l] == on) return;
    s_active[l] = on;
    s_dirty = true;
}

void ledsMax(uint8_t max) {
    if (s_max == max) return;
    s_max = max;
    s_dirty = true;
}

void ledsShow() {
    if (!s_dirty) return;
    s_dirty = false;
    int top = -1;
    for (int l = LED_LAYERS - 1; l >= 0; --l)
        if (s_active[l]) {
            top = l;
            break;
        }
    for (int slot = 0; slot < 8; ++slot) {
        CRGB &o = s_out[DESK_LED_FOR_SLOT(slot)];
        if (top < 0) {
            o = CRGB::Black;
            continue;
        }
        const uint8_t *c = s_buf[top][slot];
        o = CRGB((uint16_t)c[0] * s_max / 255, (uint16_t)c[1] * s_max / 255, (uint16_t)c[2] * s_max / 255);
    }
    FastLED.show();
}

}  // namespace hal
