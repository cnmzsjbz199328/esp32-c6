// ui_render.cpp -- see ui_render.h. All colours and geometry come from
// ui_theme.h (checked by tools/check_ui_theme.py); icons from ui_icons.h,
// which tools/render_ui_mockups.py generates from the mockup grids.
#include "ui_render.h"

#include <math.h>

#include "ui_icons.h"
#include "ui_theme.h"

namespace ui {

CardState g_card;

static Arduino_GFX *s_gfx = nullptr;
static Arduino_Canvas *s_canvas = nullptr;
static uint16_t *s_fb = nullptr;
static uint32_t s_frame_us = 0;

// ---- ring lookup table -------------------------------------------------------------
// The status ring is ~2,200 pixels. fillArc() tests every pixel of the
// bounding box in float, which is slow on the FPU-less C6, so the ring's
// pixels and their angles are computed once here; a frame is then integer
// table lookups written straight into the canvas.
struct RingPx {
    uint8_t x, y;
    uint16_t a;  // angle in half degrees (0 = 12 o'clock, clockwise); bit 15 = focus-band pixel
};
static RingPx *s_ring = nullptr;
static uint16_t s_ring_n = 0;
static constexpr uint16_t kBandBit = 1u << 15;
static int16_t s_icon_x[st::kSlots], s_icon_y[st::kSlots];

static bool build_ring() {
    const int32_t outer2 = (int32_t)theme::kRingOuterX2 * theme::kRingOuterX2;
    const int32_t inner2 = (int32_t)theme::kRingInnerX2 * theme::kRingInnerX2;
    const int32_t focus2 = (int32_t)theme::kRingFocusX2 * theme::kRingFocusX2;
    for (int pass = 0; pass < 2; pass++) {
        uint16_t n = 0;
        for (int y = 0; y < theme::kH; y++) {
            for (int x = 0; x < theme::kW; x++) {
                // Half-pixel units around the screen centre (64.0, 64.0).
                const int32_t dx = 2 * x + 1 - 2 * theme::kCx, dy = 2 * y + 1 - 2 * theme::kCy;
                const int32_t d2 = dx * dx + dy * dy;
                if (d2 > outer2 || d2 < focus2) continue;
                if (pass == 1) {
                    float deg = atan2f((float)dx, (float)-dy) * 180.0f / (float)M_PI;
                    if (deg < 0) deg += 360.0f;
                    uint16_t a = (uint16_t)((int)(deg * 2.0f + 0.5f) % 720);
                    if (d2 < inner2) a |= kBandBit;
                    s_ring[n] = {(uint8_t)x, (uint8_t)y, a};
                }
                n++;
            }
        }
        if (pass == 0) {
            s_ring = (RingPx *)malloc(sizeof(RingPx) * n);
            if (!s_ring) return false;
            s_ring_n = n;
        }
    }
    for (int k = 0; k < st::kSlots; k++) {
        const float rad = (float)(k * 45) * (float)M_PI / 180.0f;
        s_icon_x[k] = (int16_t)lroundf(theme::kCx + theme::kIconRadius * sinf(rad));
        s_icon_y[k] = (int16_t)lroundf(theme::kCy - theme::kIconRadius * cosf(rad));
    }
    return true;
}

bool begin(Arduino_GFX *gfx) {
    s_gfx = gfx;
    s_canvas = new Arduino_Canvas(theme::kW, theme::kH, gfx);
    if (s_canvas && s_canvas->begin(GFX_SKIP_OUTPUT_BEGIN)) {
        s_fb = s_canvas->getFramebuffer();
    } else {
        delete s_canvas;
        s_canvas = nullptr;
        s_fb = nullptr;
    }
    const bool ring_ok = build_ring();
    if (!ring_ok) Serial.println("[UI] ring table allocation failed");
    return s_canvas != nullptr && ring_ok;
}

bool has_canvas() { return s_canvas != nullptr; }
uint32_t last_frame_us() { return s_frame_us; }

// ---- drawing helpers -----------------------------------------------------------

static uint16_t status_color(st::Status s) {
    switch (s) {
        case st::Status::Pass: return theme::kPositive;
        case st::Status::Warn: return theme::kCaution;
        case st::Status::Fail: return theme::kDanger;
        case st::Status::Info: return theme::kMuted;
        case st::Status::Running: return theme::kPrimary;
        default: return theme::kTrack;
    }
}

static const uint8_t *glyph_for(st::Status s) {
    switch (s) {
        case st::Status::Pass: return kUiGlyphs[0];
        case st::Status::Warn: return kUiGlyphs[1];
        case st::Status::Fail: return kUiGlyphs[2];
        case st::Status::Info: return kUiGlyphs[3];
        default: return kUiGlyphs[4];
    }
}

static const char *status_label(st::Status s) {
    switch (s) {
        case st::Status::Pass: return "PASS";
        case st::Status::Warn: return "WARN";
        case st::Status::Fail: return "FAIL";
        case st::Status::Info: return "INFO";
        case st::Status::Running: return "RUN";
        default: return "WAIT";
    }
}

static inline void plot(Arduino_GFX *t, int x, int y, uint16_t c) {
    if (s_fb) s_fb[y * theme::kW + x] = c;
    else t->drawPixel(x, y, c);
}

// 1-bit bitmap (drawBitmap layout), each set pixel drawn as an s x s block.
static void bitmap_scaled(Arduino_GFX *t, int x, int y, const uint8_t *bits, int w, int h, int s, uint16_t c) {
    const int stride = (w + 7) / 8;
    for (int j = 0; j < h; j++) {
        for (int i = 0; i < w; i++) {
            if (bits[j * stride + i / 8] & (0x80 >> (i & 7))) t->fillRect(x + i * s, y + j * s, s, s, c);
        }
    }
}

static int text_w(const char *s, int size) { return (int)strlen(s) * 6 * size - size; }

static void text_at(Arduino_GFX *t, int x, int y, const char *s, uint16_t c, int size = 1) {
    t->setTextSize(size);
    t->setTextColor(c);
    t->setCursor(x, y);
    t->print(s);
}

static void text_center(Arduino_GFX *t, int cx, int y, const char *s, uint16_t c, int size = 1) {
    text_at(t, cx - text_w(s, size) / 2, y, s, c, size);
}

static void text_right(Arduino_GFX *t, int rx, int y, const char *s, uint16_t c, int size = 1) {
    text_at(t, rx - text_w(s, size), y, s, c, size);
}

// ---- status ring -----------------------------------------------------------------

// Rough duration of each test, only to sweep the running segment.
static const uint16_t kExpectMs[st::kSlots] = {40, 40, 150, 40, 1500, 4000, 40, 1600};

static int angdiff_half(int a, int b) {
    int d = abs(a - b) % 720;
    return d > 360 ? 720 - d : d;
}

static void draw_ring(Arduino_GFX *t, const st::Model &m, uint32_t now) {
    // The 6 px focus band follows the animated focus on Overview, and sits on
    // the running slot during Scan; Detail pages have no ring.
    int band_half = -1;
    if (m.page == st::Page::Overview) band_half = st::focus_angle_x10(m, now) / 5;
    else if (m.running >= 0) band_half = m.running * 90;
    uint32_t prog_q8 = 0;
    if (m.running >= 0) {
        prog_q8 = (now - m.running_since_ms) * 256u / kExpectMs[m.running];
        prog_q8 = constrain(prog_q8, 26u, 243u);  // 10 %..95 % until the result arrives
    }
    const int seg_half = theme::kSegHalfDeg * 2;  // 38 half degrees
    for (uint16_t i = 0; i < s_ring_n; i++) {
        const RingPx &p = s_ring[i];
        const int a = p.a & (kBandBit - 1);
        const int slot = ((a + 45) / 90) % st::kSlots;
        int off = a - slot * 90;
        if (off > 360) off -= 720;
        if (abs(off) > seg_half) continue;  // the 7 deg gap between segments
        if ((p.a & kBandBit) && (band_half < 0 || angdiff_half(a, band_half) > seg_half)) continue;
        const st::Status s = m.status[slot];
        uint16_t c;
        if (s == st::Status::Running) {
            c = ((uint32_t)(off + seg_half) * 256u <= prog_q8 * (uint32_t)(2 * seg_half)) ? theme::kPrimary
                                                                                           : theme::kTrack;
        } else {
            c = status_color(s);
        }
        plot(t, p.x, p.y, c);
    }
}

static void draw_ring_icons(Arduino_GFX *t, const st::Model &m, int highlight) {
    for (int k = 0; k < st::kSlots; k++) {
        const st::Status s = m.status[k];
        uint16_t c = (s == st::Status::Pending) ? theme::kDim : status_color(s);
        if (k == highlight) c = theme::kText;
        t->drawBitmap(s_icon_x[k] - UI_ICON_W / 2, s_icon_y[k] - UI_ICON_H / 2, kUiIcons[k], UI_ICON_W, UI_ICON_H, c);
    }
}

static void draw_corner_counts(Arduino_GFX *t, const st::Model &m) {
    struct Corner { st::Status s; int x, y; bool right; };
    const Corner corners[4] = {{st::Status::Pass, 2, 2, false}, {st::Status::Warn, 125, 2, true},
                               {st::Status::Fail, 2, 117, false}, {st::Status::Info, 125, 117, true}};
    for (const Corner &k : corners) {
        const int n = st::count(m, k.s);
        const uint16_t c = n ? status_color(k.s) : theme::kDim;
        char num[4];
        snprintf(num, sizeof(num), "%d", n);
        if (!k.right) {
            t->drawBitmap(k.x, k.y, glyph_for(k.s), UI_GLYPH_W, UI_GLYPH_H, c);
            text_at(t, k.x + 11, k.y, num, c);
        } else {
            const int w = text_w(num, 1);
            text_right(t, k.x, k.y, num, c);
            t->drawBitmap(k.x - w - 11, k.y, glyph_for(k.s), UI_GLYPH_W, UI_GLYPH_H, c);
        }
    }
}

// ---- pages -------------------------------------------------------------------------

static void render_scan(Arduino_GFX *t, const st::Model &m, const hw::Data &d, uint32_t now) {
    draw_ring(t, m, now);
    draw_ring_icons(t, m, -1);
    char buf[16];
    snprintf(buf, sizeof(buf), "%d/%d", st::completed(m), st::kSlots);
    text_at(t, 2, 2, buf, theme::kMuted);
    if (m.running >= 0) {
        bitmap_scaled(t, theme::kCx - UI_ICON_W, 41, kUiIcons[m.running], UI_ICON_W, UI_ICON_H, 2, theme::kPrimary);
        text_center(t, theme::kCx, 75, hw::ui_name(m.running), theme::kText);
    } else if (m.scan_complete) {
        text_center(t, theme::kCx, 52, "done", theme::kText);
        snprintf(buf, sizeof(buf), "%dP %dW %dF", st::count(m, st::Status::Pass), st::count(m, st::Status::Warn),
                 st::count(m, st::Status::Fail));
        text_center(t, theme::kCx, 66, buf, theme::kMuted);
    }
    (void)d;
}

static void render_overview(Arduino_GFX *t, const st::Model &m, const hw::Data &d, uint32_t now) {
    draw_ring(t, m, now);
    // Icons: the focused one turns white once the move has landed; while the
    // focus circle slides, every icon keeps its status colour.
    draw_ring_icons(t, m, m.animating ? -1 : m.focus);
    const float rad = (float)st::focus_angle_x10(m, now) * (float)M_PI / 1800.0f;
    const int fx = (int)lroundf(theme::kCx + theme::kIconRadius * sinf(rad));
    const int fy = (int)lroundf(theme::kCy - theme::kIconRadius * cosf(rad));
    t->drawCircle(fx, fy, theme::kFocusCircleR, theme::kPrimary);

    const int k = m.focus;
    const st::Status s = m.status[k];
    bitmap_scaled(t, theme::kCx - UI_GLYPH_W, 43, glyph_for(s), UI_GLYPH_W, UI_GLYPH_H, 2, status_color(s));
    text_center(t, theme::kCx, 61, hw::ui_name(k), theme::kText);
    text_center(t, theme::kCx, 72, d.r[k].metric, theme::kMuted);
    draw_corner_counts(t, m);
}

// Shared Detail frame: header bar, status pill, page dots (P2 fills the body).
static void draw_card_frame(Arduino_GFX *t, const st::Model &m, int k) {
    t->fillRect(0, 0, theme::kW, theme::kHeaderH, theme::kPanel);
    t->drawBitmap(1, 0, kUiIcons[k], UI_ICON_W, UI_ICON_H, theme::kText);
    text_at(t, 20, 4, hw::ui_name(k), theme::kText);
    const st::Status s = m.status[k];
    const char *label = status_label(s);
    const uint16_t c = status_color(s);
    const int x1 = theme::kW - 3, x0 = x1 - text_w(label, 1) - 16;
    t->fillRoundRect(x0, 2, x1 - x0 + 1, 12, 5, theme::kBg);
    t->drawRoundRect(x0, 2, x1 - x0 + 1, 12, 5, c);
    t->drawBitmap(x0 + 3, 4, glyph_for(s), UI_GLYPH_W, UI_GLYPH_H, c);
    text_at(t, x0 + 13, 4, label, c);

    const int dx0 = theme::kCx - (st::kSlots * 9) / 2 + 4;
    for (int i = 0; i < st::kSlots; i++) {
        const int x = dx0 + i * 9;
        const uint16_t dc = m.status[i] == st::Status::Pending ? theme::kTrack : status_color(m.status[i]);
        if (i == k) {
            t->fillCircle(x, theme::kDotsY, 3, dc);
            t->drawCircle(x, theme::kDotsY, 3, theme::kText);
        } else {
            t->fillRect(x - 1, theme::kDotsY - 1, 2, 2, dc);
        }
    }
}

// ---- detail cards (P2, docs/02_UI_REDESIGN_PLAN.md section 5.3) ------------------------

int light_percent(uint8_t level) {
    static const int kLevels[kLightLevels] = {100, 50, 25, 0};
    return kLevels[level % kLightLevels];
}

// "(+) label": only for actions that can't be discovered otherwise (s.1.1).
static void hint(Arduino_GFX *t, int x, int y, const char *label) {
    t->drawCircle(x + 4, y + 4, 4, theme::kDim);
    t->drawFastHLine(x + 2, y + 4, 5, theme::kDim);
    t->drawFastVLine(x + 4, y + 2, 5, theme::kDim);
    text_at(t, x + 11, y + 1, label, theme::kDim);
}

static uint16_t grey(int level, int steps) {
    const uint32_t g = (uint32_t)(255 * level / (steps - 1));
    return theme::rgb565((g << 16) | (g << 8) | g);
}

static void lcd_edges(Arduino_GFX *t) {
    // Outermost pixel rows/columns, one pure colour per edge (V4 pattern).
    t->drawFastHLine(0, 0, theme::kW, theme::kPatRed);
    t->drawFastVLine(theme::kW - 1, 0, theme::kH, theme::kPatGreen);
    t->drawFastHLine(0, theme::kH - 1, theme::kW, theme::kPatBlue);
    t->drawFastVLine(0, 0, theme::kH, theme::kPatYellow);
}

static void card_lcd(Arduino_GFX *t, const st::Model &m) {
    const uint8_t p = g_card.lcd_pattern % kLcdPatterns;
    if (p == 2) {  // full white: dead pixels, backlight bleed. Deliberately no header or
                   // page dots (deviation from the shared card frame, 02 s.11.2)
        t->fillScreen(theme::kPatWhite);
        return;
    }
    draw_card_frame(t, m, hw::kLcd);
    if (p == 0) {
        static const uint16_t kBars[8] = {theme::kPatWhite, theme::kPatYellow, theme::kPatCyan, theme::kPatGreen,
                                          theme::kPatMagenta, theme::kPatRed, theme::kPatBlue, theme::kPatBlack};
        for (int i = 0; i < 8; i++) t->fillRect(i * 16, 20, 16, 34, kBars[i]);
        for (int i = 0; i < 16; i++) t->fillRect(i * 8, 58, 8, 18, grey(i, 16));
        for (int y = 80; y < 102; y++)
            for (int x = 8; x < 120; x++) plot(t, x, y, ((x + y) & 1) ? theme::kPatWhite : theme::kPatBlack);
        text_center(t, theme::kCx, 106, "edges R G B Y", theme::kDim);
    } else {
        for (int i = 0; i < 32; i++) t->fillRect(i * 4, 20, 4, 82, grey(i, 32));
        text_center(t, theme::kCx, 106, "grey ramp 32", theme::kDim);
    }
    lcd_edges(t);
}

static void card_light(Arduino_GFX *t, const st::Model &m, const hw::Data &d) {
    draw_card_frame(t, m, hw::kLight);
    char buf[12];
    snprintf(buf, sizeof(buf), "%d%%", d.bl_percent);
    text_center(t, theme::kCx, 28, buf, theme::kText, 3);
    t->drawRect(13, 62, 102, 14, theme::kMuted);
    t->fillRect(14, 63, d.bl_percent, 12, theme::kPrimary);
    text_center(t, theme::kCx, 84, d.bl_pwm ? "LEDC 5kHz 10-bit" : "no PWM", theme::kDim);
    hint(t, 38, 102, "level");
}

static void card_audio(Arduino_GFX *t, const st::Model &m, const hw::Data &d) {
    draw_card_frame(t, m, hw::kAudio);
    t->fillRoundRect(3, 46, 31, 35, 4, theme::kPanel);
    t->drawRoundRect(3, 46, 31, 35, 4, theme::kMuted);
    text_center(t, 18, 58, "C6", theme::kText);
    text_center(t, 18, 85, "I2C", theme::kDim);
    t->fillRect(34, 62, 11, 2, theme::kPrimary);   // trunk
    t->fillRect(43, 35, 2, 59, theme::kPrimary);
    t->fillRect(43, 35, 13, 2, theme::kPrimary);   // branches
    t->fillRect(43, 92, 13, 2, theme::kPrimary);
    struct Chip { int y; const char *name, *addr; bool ok; };
    const Chip chips[2] = {{22, "ES8311", "0x18 DAC", d.es8311}, {78, "ES7210", "0x40 MIC", d.es7210}};
    for (const Chip &c : chips) {
        const uint16_t col = c.ok ? theme::kPositive : theme::kDanger;
        t->fillRoundRect(56, c.y, 69, 28, 4, theme::kPanel);
        t->drawRoundRect(56, c.y, 69, 28, 4, col);
        text_at(t, 60, c.y + 4, c.name, theme::kText);
        t->drawBitmap(113, c.y + 4, glyph_for(c.ok ? st::Status::Pass : st::Status::Fail), UI_GLYPH_W, UI_GLYPH_H, col);
        text_at(t, 60, c.y + 16, c.addr, theme::kMuted);
    }
    // Honest coverage marker: the I2S data path is not exercised (P3 skipped).
    text_at(t, 3, 109, "I2S", theme::kDim);
    text_right(t, 124, 109, "NOT TESTED", theme::kCaution);
}

static void key_box(Arduino_GFX *t, int x, const char *name, bool down, uint16_t presses) {
    t->fillRoundRect(x, 24, 48, 30, 6, down ? theme::kPrimary : theme::kPanel);
    t->drawRoundRect(x, 24, 48, 30, 6, theme::kMuted);
    text_center(t, x + 24, 35, name, down ? theme::kBg : theme::kText);
    char buf[10];
    snprintf(buf, sizeof(buf), "x%u", presses);
    text_center(t, x + 24, 60, buf, theme::kMuted);
}

static void card_keys(Arduino_GFX *t, const st::Model &m, const hw::Data &d, uint32_t now) {
    draw_card_frame(t, m, hw::kKeys);
    key_box(t, 10, "BOOT", g_card.keys_test && g_card.boot_down, g_card.boot_presses);
    key_box(t, 70, "PLUS", g_card.keys_test && g_card.plus_down, g_card.plus_presses);
    char buf[24];
    if (g_card.keys_test) {
        const bool pressed_yet = g_card.boot_presses || g_card.plus_presses;
        const uint32_t window = pressed_yet ? kKeysTestIdleMs : kKeysTestFirstMs;
        const uint32_t idle = now - g_card.keys_last_ms;
        const uint32_t left = idle >= window ? 0 : (window - idle + 999) / 1000;
        snprintf(buf, sizeof(buf), "test mode  %lus", (unsigned long)left);
        text_center(t, theme::kCx, 76, buf, theme::kCaution);
    } else {
        const bool ok = d.boot_idle_high && d.plus_idle_high;
        text_center(t, theme::kCx, 76, ok ? "idle HIGH ok" : "held at test?", ok ? theme::kPositive : theme::kCaution);
    }
    if (g_card.last_press_ms) {
        snprintf(buf, sizeof(buf), "last %lu ms", (unsigned long)g_card.last_press_ms);
        text_center(t, theme::kCx, 88, buf, theme::kDim);
    }
    if (!g_card.keys_test) hint(t, 38, 102, "test");
}

static void card_sd(Arduino_GFX *t, const st::Model &m, const hw::Data &d) {
    draw_card_frame(t, m, hw::kSd);
    const bool ok = d.sd_ok_try > 0;
    const uint16_t c = ok ? theme::kPositive : theme::kCaution;
    bitmap_scaled(t, 6, 21, kUiIcons[hw::kSd], UI_ICON_W, UI_ICON_H, 2, c);
    text_at(t, 44, 22, "mount", theme::kMuted);
    char buf[16];
    if (ok) snprintf(buf, sizeof(buf), "OK");
    else snprintf(buf, sizeof(buf), "0/%d", d.sd_tries ? d.sd_tries : hw::kSdAttempts);
    text_at(t, 44, 33, buf, c, 2);
    if (ok) {  // under "OK", not beside it: "29819 MB" would touch the right edge
        snprintf(buf, sizeof(buf), "%lu MB", (unsigned long)d.sd_mb);
        text_at(t, 44, 50, buf, theme::kMuted);
    }
    for (int i = 0; i < hw::kSdAttempts; i++) {  // one cell per attempt, shape = outcome
        const int x = 8 + i * 23;
        const bool tried = i < d.sd_tries;
        const bool good = ok && i + 1 == d.sd_ok_try;
        const uint16_t cc = !tried ? theme::kTrack : good ? theme::kPositive : theme::kCaution;
        t->drawRect(x, 60, 19, 17, cc);
        if (tried) t->drawBitmap(x + 5, 64, glyph_for(good ? st::Status::Pass : st::Status::Fail), UI_GLYPH_W, UI_GLYPH_H, cc);
    }
    // Facts already bench-confirmed, so a WARN isn't misread as a pin bug.
    t->drawBitmap(8, 86, glyph_for(st::Status::Pass), UI_GLYPH_W, UI_GLYPH_H, theme::kPositive);
    text_at(t, 20, 86, "pins", theme::kMuted);
    t->drawBitmap(66, 86, glyph_for(st::Status::Pass), UI_GLYPH_W, UI_GLYPH_H, theme::kPositive);
    text_at(t, 78, 86, "400k", theme::kMuted);
    if (g_card.sd_retrying) {
        text_center(t, theme::kCx, 104, "retrying...", theme::kPrimary);
    } else if (g_card.sd_retries) {  // a successful retry looks like the boot result: say it ran
        snprintf(buf, sizeof(buf), "retried x%u", g_card.sd_retries);
        hint(t, 26, 102, buf);
    } else {
        hint(t, 38, 102, "retry");
    }
}

static void card_wifi(Arduino_GFX *t, const st::Model &m, const hw::Data &d, uint32_t now) {
    draw_card_frame(t, m, hw::kWifi);
    if (g_card.wifi_rescanning) {
        static const char *const kDots[4] = {"scanning", "scanning.", "scanning..", "scanning..."};
        text_at(t, 34, 60, kDots[(now / 300) % 4], theme::kPrimary);
        return;
    }
    char buf[16];
    snprintf(buf, sizeof(buf), "%d", d.wifi_count < 0 ? 0 : d.wifi_count);
    text_at(t, 6, 20, buf, theme::kText, 3);
    text_at(t, 8 + text_w(buf, 3), 34, "APs", theme::kMuted);
    if (d.wifi_bars) {
        text_right(t, 122, 21, "best", theme::kDim);
        snprintf(buf, sizeof(buf), "%d dBm", d.wifi_best);
        text_right(t, 122, 33, buf, d.wifi_best >= -60 ? theme::kPositive : theme::kPrimary);
    }
    const int base = 112, span = 52;  // -100 dBm .. -30 dBm -> 0 .. 52 px
    t->drawFastHLine(6, base + 1, 116, theme::kTrack);
    const int y70 = base - (100 - 70) * span / 70;  // -70 dBm reference
    for (int x = 6; x < 122; x += 4) plot(t, x, y70, theme::kDim);
    for (int i = 0; i < d.wifi_bars; i++) {
        const int r = d.wifi_rssi[i];
        const int h = constrain((r + 100) * span / 70, 2, span);
        const uint16_t c = r >= -60 ? theme::kPositive : r >= -75 ? theme::kPrimary : theme::kDim;
        t->fillRect(8 + i * 16, base - h, 11, h, c);
    }
    hint(t, 38, 44, "rescan");
}

static void card_batt(Arduino_GFX *t, const st::Model &m, const hw::Data &d) {
    draw_card_frame(t, m, hw::kBatt);
    char buf[12];
    snprintf(buf, sizeof(buf), "%d", d.bat_raw);
    text_center(t, theme::kCx, 22, buf, theme::kText, 3);
    text_center(t, theme::kCx, 48, "RAW ADC, no mV", theme::kDim);
    const int x0 = 8, y0 = 62, w = 112, h = 48;
    t->drawRect(x0, y0, w, h, theme::kTrack);
    const int n = g_card.bat_n;
    if (n < 2) {
        text_center(t, theme::kCx, y0 + 20, "sampling 1 Hz", theme::kDim);
        return;
    }
    int lo = g_card.bat_hist[0], hi = lo;
    for (int i = 1; i < n; i++) {
        lo = min(lo, (int)g_card.bat_hist[i]);
        hi = max(hi, (int)g_card.bat_hist[i]);
    }
    lo -= 2;
    hi += 2;  // keep a flat line off the border
    int px = 0, py = 0;
    for (int i = 0; i < n; i++) {
        const int x = x0 + 1 + i * (w - 3) / (kBatHist - 1);
        const int y = y0 + h - 2 - (g_card.bat_hist[i] - lo) * (h - 3) / (hi - lo);
        if (i) t->drawLine(px, py, x, y, theme::kPrimary);
        px = x;
        py = y;
    }
    snprintf(buf, sizeof(buf), "%d", hi - 2);
    text_at(t, x0 + 2, y0 + 2, buf, theme::kDim);
    snprintf(buf, sizeof(buf), "%d", lo + 2);
    text_at(t, x0 + 2, y0 + h - 9, buf, theme::kDim);
}

static void card_led(Arduino_GFX *t, const st::Model &m) {
    draw_card_frame(t, m, hw::kLed);
    const int cy = 62;
    for (int k = 0; k < st::kSlots; k++) {  // same slot geometry as the status ring
        const float rad = (float)(k * 45) * (float)M_PI / 180.0f;
        const int x = (int)lroundf(theme::kCx + 34 * sinf(rad));
        const int y = (int)lroundf(cy - 34 * cosf(rad));
        const uint32_t rgb = g_card.led_slot_rgb[k];
        if (rgb) t->fillCircle(x, y, 6, theme::rgb565(rgb));
        else t->drawCircle(x, y, 6, theme::kTrack);
    }
    text_center(t, theme::kCx, cy - 9, g_card.led_mode_name ? g_card.led_mode_name : "?", theme::kText);
    char buf[8];
    snprintf(buf, sizeof(buf), "%u/%u", g_card.led_mode + 1, g_card.led_modes);
    text_center(t, theme::kCx, cy + 3, buf, theme::kDim);
    hint(t, 38, 102, "mode");
}

static void render_detail(Arduino_GFX *t, const st::Model &m, const hw::Data &d, uint32_t now) {
    switch (m.focus) {
        case hw::kLcd: card_lcd(t, m); break;
        case hw::kLight: card_light(t, m, d); break;
        case hw::kAudio: card_audio(t, m, d); break;
        case hw::kKeys: card_keys(t, m, d, now); break;
        case hw::kSd: card_sd(t, m, d); break;
        case hw::kWifi: card_wifi(t, m, d, now); break;
        case hw::kBatt: card_batt(t, m, d); break;
        case hw::kLed: card_led(t, m); break;
        default: draw_card_frame(t, m, m.focus); break;
    }
}

void render(const st::Model &m, const hw::Data &d, uint32_t now_ms) {
    if (!s_gfx) return;
    const uint32_t t0 = micros();
    Arduino_GFX *t = s_canvas ? (Arduino_GFX *)s_canvas : s_gfx;
    t->fillScreen(theme::kBg);
    switch (m.page) {
        case st::Page::Scan: render_scan(t, m, d, now_ms); break;
        case st::Page::Overview: render_overview(t, m, d, now_ms); break;
        case st::Page::Detail: render_detail(t, m, d, now_ms); break;
    }
    if (s_canvas) s_canvas->flush();
    s_frame_us = micros() - t0;
}

void screenshot(Print &out) {
    if (!s_fb) {
        out.println("[SHOT] unavailable (no canvas)");
        return;
    }
    out.printf("[SHOT] %d %d RGB565LE %d\n", theme::kW, theme::kH, theme::kW * theme::kH * 2);
    out.write((const uint8_t *)s_fb, theme::kW * theme::kH * 2);
    out.print("\n[SHOT] END\n");
}

}  // namespace ui
