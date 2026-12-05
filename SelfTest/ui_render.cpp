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

static void render_detail(Arduino_GFX *t, const st::Model &m, const hw::Data &d, uint32_t now) {
    const int k = m.focus;
    draw_card_frame(t, m, k);
    // P1 body: the key value, large. P2 replaces this per card.
    text_center(t, theme::kCx, 56, d.r[k].metric, status_color(m.status[k]), 2);
    (void)now;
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
