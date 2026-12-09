// Platform interfaces the mini-app runtime needs. The device implements them
// on top of Arduino_GFX / FastLED / esp_timer; host tests implement them with
// counters. The runtime never touches hardware directly.
#pragma once

#include <stddef.h>
#include <stdint.h>
#include "../core/led_fx.h"

namespace rt {

// Drawing target. Coordinates are already range-checked by the runtime
// (|v| <= kCoordLimit, radius <= kRadiusLimit), so implementations may pass
// them straight to a clipping graphics library.
class Gfx {
public:
    virtual ~Gfx() {}
    virtual int width() const = 0;
    virtual int height() const = 0;
    virtual void fillScreen(uint16_t c) = 0;
    virtual void pixel(int x, int y, uint16_t c) = 0;
    virtual void hline(int x, int y, int w, uint16_t c) = 0;
    virtual void vline(int x, int y, int h, uint16_t c) = 0;
    virtual void line(int x0, int y0, int x1, int y1, uint16_t c) = 0;
    virtual void rect(int x, int y, int w, int h, uint16_t c) = 0;
    virtual void fillRect(int x, int y, int w, int h, uint16_t c) = 0;
    virtual void roundRect(int x, int y, int w, int h, int r, uint16_t c) = 0;
    virtual void fillRoundRect(int x, int y, int w, int h, int r, uint16_t c) = 0;
    virtual void circle(int x, int y, int r, uint16_t c) = 0;
    virtual void fillCircle(int x, int y, int r, uint16_t c) = 0;
    virtual void tri(int x0, int y0, int x1, int y1, int x2, int y2, uint16_t c) = 0;
    virtual void fillTri(int x0, int y0, int x1, int y1, int x2, int y2, uint16_t c) = 0;
    // Built-in 6x8 cell font scaled by `size` (1..4). `s` is NUL-terminated ASCII.
    virtual void text(const char *s, int x, int y, uint16_t c, int size) = 0;
    // RGB565 bitmap, row-major. With `use_key`, pixels equal to `key` are skipped.
    virtual void bitmap(int x, int y, const uint16_t *px, int w, int h, bool use_key, uint16_t key) = 0;
};

class Platform {
public:
    virtual ~Platform() {}
    virtual int64_t nowUs() = 0;          // monotonic
    virtual void armBudget(int64_t) {}
    // May conservatively expire early. Precise checks still guard VM hooks,
    // IO chunks and callback completion; this is the cheap C-binding path.
    virtual bool budgetExpired(int64_t deadline_us) { return nowUs() > deadline_us; }
    virtual uint32_t random32() = 0;      // hardware RNG on device
    // Local wall-clock time; false when the clock has never been set.
    virtual bool wallTime(int *year, int *month, int *day, int *hour, int *min, int *sec,
                          int *wday) = 0;
    virtual void appLog(const char *app_id, const char *msg) = 0;
    // LED ring by UI slot (0 = 12 o'clock, clockwise). The platform maps slots
    // to physical LEDs and applies the system brightness cap.
    virtual void ledSet(int slot, uint8_t r, uint8_t g, uint8_t b) = 0;
    virtual void ledClear() = 0;
    virtual void ledFx(const desk::FxSpec &spec) = 0;
    virtual void ledFlash(const desk::FxSpec &spec) = 0;
    virtual size_t freeHeap() = 0;        // system heap left (safety floor check)
};

constexpr int kCoordLimit = 4096;
constexpr int kRadiusLimit = 512;
constexpr int kTextMaxChars = 64;

}  // namespace rt
