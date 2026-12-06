// led_mirror.cpp -- see led_mirror.h. Colours come from ui_theme.h only.
#include "led_mirror.h"

#include <Arduino.h>
#include <FastLED.h>

#include "pins.h"
#include "ui_theme.h"

namespace led {

static CRGB s_leds[RGB_LED_COUNT];
static CRGB s_shown[RGB_LED_COUNT];
static Mode s_mode = Mode::Status;
static uint32_t s_last_ms = 0;

static CRGB from_token(uint32_t rgb, uint8_t scale) {
    CRGB c((rgb >> 16) & 0xFF, (rgb >> 8) & 0xFF, rgb & 0xFF);
    c.nscale8_video(scale);
    return c;
}

static uint32_t status_token(st::Status s) {
    switch (s) {
        case st::Status::Pass: return theme::kPositive888;
        case st::Status::Warn: return theme::kCaution888;
        case st::Status::Fail: return theme::kDanger888;
        case st::Status::Info: return theme::kMuted888;
        case st::Status::Running: return theme::kPrimary888;
        default: return 0;
    }
}

void begin() {
    // Colour order RGB, not the usual WS2812B GRB: bench 2026-12-06 showed red
    // and green swapped with GRB (sky blue looked purple, red looked green).
    // The official Arduino example 03_ws2812b_example uses COLOR_ORDER RGB,
    // and the official BSP passes (g, r, b) into a GRB led_strip, i.e. the same
    // swap. See pins.h.
    FastLED.addLeds<WS2812B, PIN_RGB_LED, RGB_LED_ORDER>(s_leds, RGB_LED_COUNT);
    FastLED.setBrightness(255);  // scaling is done per colour from the theme
    FastLED.clear(true);
    fill_solid(s_shown, RGB_LED_COUNT, CRGB(0, 0, 0));
}

void sweep_selftest() {
    for (int i = 0; i < RGB_LED_COUNT; i++) {
        fill_solid(s_leds, RGB_LED_COUNT, CRGB(0, 0, 0));
        s_leds[i] = from_token(theme::kText888, theme::kLedRunMax);
        FastLED.show();
        delay(80);
    }
    const uint32_t floods[3] = {theme::kDanger888, theme::kPositive888, theme::kPrimary888};
    for (uint32_t c : floods) {
        fill_solid(s_leds, RGB_LED_COUNT, from_token(c, theme::kLedRunMax));
        FastLED.show();
        delay(250);
    }
    fill_solid(s_leds, RGB_LED_COUNT, CRGB(0, 0, 0));
    FastLED.show();
    fill_solid(s_shown, RGB_LED_COUNT, CRGB(0, 0, 0));
}

void set_mode(Mode m) { s_mode = m; }
Mode mode() { return s_mode; }

const char *mode_name(Mode m) {
    switch (m) {
        case Mode::Status: return "status";
        case Mode::Chase: return "chase";
        case Mode::Red: return "red";
        case Mode::Green: return "green";
        case Mode::Blue: return "blue";
        default: return "?";
    }
}

void next_mode() { s_mode = (Mode)(((uint8_t)s_mode + 1) % (uint8_t)Mode::kCount); }

uint32_t slot_rgb(const st::Model &m, int slot, uint32_t now_ms) {
    switch (s_mode) {
        case Mode::Status: return status_token(m.status[slot]);
        case Mode::Chase: return (int)((now_ms / 125) % st::kSlots) == slot ? theme::kPrimary888 : 0;
        case Mode::Red: return theme::kDanger888;
        case Mode::Green: return theme::kPositive888;
        case Mode::Blue: return theme::kPrimary888;
        default: return 0;
    }
}

void update(const st::Model &m, uint32_t now_ms) {
    if (now_ms - s_last_ms < theme::kFrameMs) return;
    s_last_ms = now_ms;

    fill_solid(s_leds, RGB_LED_COUNT, CRGB(0, 0, 0));
    switch (s_mode) {
        case Mode::Status: {
            const int focus = (m.page == st::Page::Scan) ? m.running : m.focus;
            for (int k = 0; k < st::kSlots; k++) {
                const st::Status s = m.status[k];
                uint8_t level = (k == focus) ? theme::kLedFocus : theme::kLedDim;
                if (s == st::Status::Running) {
                    // Pulse the slot under test: triangle wave, ~1 s period.
                    const uint32_t ph = (now_ms - m.running_since_ms) % 1000;
                    const uint32_t tri = ph < 500 ? ph : 1000 - ph;
                    level = (uint8_t)(theme::kLedDim + (theme::kLedRunMax - theme::kLedDim) * tri / 500);
                }
                const uint32_t tok = status_token(s);
                if (tok) s_leds[kLedForSlot[k]] = from_token(tok, level);
            }
            break;
        }
        case Mode::Chase: {
            // One bright dot running clockwise in screen order, so its path
            // can be compared with the on-screen mirror.
            const int k = (int)((now_ms / 125) % st::kSlots);
            s_leds[kLedForSlot[k]] = from_token(theme::kPrimary888, theme::kLedRunMax);
            break;
        }
        case Mode::Red: fill_solid(s_leds, RGB_LED_COUNT, from_token(theme::kDanger888, theme::kLedFocus)); break;
        case Mode::Green: fill_solid(s_leds, RGB_LED_COUNT, from_token(theme::kPositive888, theme::kLedFocus)); break;
        case Mode::Blue: fill_solid(s_leds, RGB_LED_COUNT, from_token(theme::kPrimary888, theme::kLedFocus)); break;
        default: break;
    }
    bool changed = false;
    for (int i = 0; i < RGB_LED_COUNT; i++) changed |= (s_leds[i] != s_shown[i]);
    if (changed) {
        FastLED.show();
        for (int i = 0; i < RGB_LED_COUNT; i++) s_shown[i] = s_leds[i];
    }
}

}  // namespace led
