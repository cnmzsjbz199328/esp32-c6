#include "ui.h"

#include <Arduino.h>
#include <string.h>

#include "../app/host.h"
#include "../core/gesture.h"
#include "../hal/buttons.h"
#include "../hal/display.h"
#include "../hal/leds.h"
#include "../sys/auth.h"
#include "../sys/appsvc.h"
#include "../sys/catalog.h"
#include "../sys/clock.h"
#include "../sys/net.h"
#include "../sys/settings.h"
#include "screens.h"

namespace ui {

namespace {
constexpr int kStackMax = 8;
constexpr uint32_t kSysLongMs = 600;
constexpr uint32_t kAppExitMs = 1000;
constexpr uint32_t kClickMaxMs = 600;

Screen *s_stack[kStackMax];
int s_depth = 0;
bool s_dirty = true;
uint32_t s_last_render = 0;
desk::Gesture s_g[2];
char s_toast[48] = {};
uint32_t s_toast_until = 0;
bool s_pair_overlay = false;
bool s_hold_progress = false;
uint32_t s_last_input = 0;
bool s_dimmed = false;
bool s_swallow_next_release[2] = {false, false};
sys::Settings s_set;
uint32_t s_release_at[2] = {0, 0};  // injected long presses

void updateSystemLeds();

void applyBacklight() { hal::backlight(s_dimmed ? s_set.dim_level : s_set.brightness); }

void setDimmed(bool d) {
    if (s_dimmed == d) return;
    s_dimmed = d;
    applyBacklight();
    hal::ledsDim(d ? s_set.dim_level : 1, d ? (s_set.brightness ? s_set.brightness : 1) : 1);
    Serial.printf("[UI] %s: backlight %d%%\n", d ? "idle, dimmed" : "wake", d ? s_set.dim_level : s_set.brightness);
}

void deliver(Key k, Ev e, uint32_t t) {
    Screen *s = top();
    if (!s) return;
    if (k == Key::B && e == Ev::Long && (s->isApp() || s_depth > 1)) {
        s_hold_progress = false;
        hal::ledFx(hal::LED_FEEDBACK, {desk::Fx::Off, {}, 0, 0, 0, 0, 0, 0});
        hal::ledFlash(hal::LED_FEEDBACK,
            {desk::Fx::Flash, desk::kLedAccent, desk::kLvlMax, 0, 0, 0, 1, millis()});
    }
    s->event(Event{k, e, t});
    updateSystemLeds();  // the LED marker follows the selection, not only screen changes
    s_dirty = true;
}

void routeApp(uint8_t key, uint8_t ev, uint32_t t, uint32_t measured = 0) {
    // A: everything to the app. B: only click; long = system exit.
    if (key == hal::KEY_A) {
        if (ev & desk::Gesture::DOWN) app::key('a', "down", t, measured);
        if (ev & desk::Gesture::LONG) app::key('a', "long", t, measured);
        if (ev & desk::Gesture::UP) app::key('a', "up", t, measured);
        if (ev & desk::Gesture::CLICK) app::key('a', "click", t, measured);
    } else {
        if (ev & desk::Gesture::CLICK) app::key('b', "click", t);
        if (ev & desk::Gesture::LONG) deliver(Key::B, Ev::Long, t);  // AppScreen exits
    }
    // Failures/exit requests are handled by AppScreen::tick
}

void handleEdges(uint32_t now) {
    hal::BtnEdge e;
    const bool app_top = top() && top()->isApp();
    while (hal::buttonsPop(&e)) {
        if (!e.injected) hal::ledDebugStop();
        s_last_input = now;
        if (s_dimmed && e.injected) setDimmed(false);  // remote keys wake and act
        if (s_dimmed && !e.injected) {  // a physical first press only wakes the screen
            setDimmed(false);
            if (e.down) {
                s_swallow_next_release[e.key] = true;
                s_g[e.key].onDown(e.t_ms);
                s_g[e.key].swallow();
                Serial.printf("[key] %s down (wake only)\n", e.key == hal::KEY_A ? "A" : "B");
            }
            continue;
        }
        const uint32_t lim = (app_top && e.key == hal::KEY_B) ? kAppExitMs : kSysLongMs;
        if (!e.down) {
            // A slow loop can see the release after the long threshold passed:
            // judge the long press by the release's edge time, before the release.
            const uint8_t lp = s_g[e.key].poll(e.t_ms, lim);
            if (lp) {
                Serial.printf("[key] %s long\n", e.key == hal::KEY_A ? "A" : "B");
                if (app_top) routeApp(e.key, lp, e.t_ms, e.measurement);
                else deliver(e.key == hal::KEY_A ? Key::A : Key::B, Ev::Long, e.t_ms);
                if (top() && top()->isApp() != app_top) {  // the long press left the app
                    s_g[e.key].onUp(e.t_ms, kClickMaxMs);
                    continue;
                }
            }
        }
        uint8_t ev = e.down ? s_g[e.key].onDown(e.t_ms) : s_g[e.key].onUp(e.t_ms, kClickMaxMs);
        if (!e.down && s_swallow_next_release[e.key]) {
            s_swallow_next_release[e.key] = false;
            continue;
        }
        if (!ev) continue;
        if (ev & desk::Gesture::CLICK)
            Serial.printf("[key] %s click%s\n", e.key == hal::KEY_A ? "A" : "B", e.injected ? " (injected)" : "");
        if (app_top) routeApp(e.key, ev, e.t_ms, e.measurement);
        else if (ev & desk::Gesture::CLICK) deliver(e.key == hal::KEY_A ? Key::A : Key::B, Ev::Click, e.t_ms);
    }
    // long presses
    for (uint8_t k = 0; k < 2; ++k) {
        const uint32_t lim = (app_top && k == hal::KEY_B) ? kAppExitMs : kSysLongMs;
        const uint8_t ev = s_g[k].poll(now, lim);
        if (!ev) continue;
        Serial.printf("[key] %s long\n", k == hal::KEY_A ? "A" : "B");
        if (app_top) routeApp(k, ev, now);
        else deliver(k == hal::KEY_A ? Key::A : Key::B, Ev::Long, now);
    }
    if (app_top) app::setHeld(s_g[0].held(), s_g[1].held());
}

void updateHoldLeds(uint32_t now) {
    const bool app_top = top() && top()->isApp();
    const uint32_t held = s_g[1].heldFor(now);
    if ((app_top || s_depth > 1) && s_g[1].held() && !s_g[1].longFired() && held >= 200) {
        const uint32_t end = app_top ? kAppExitMs : kSysLongMs;
        const uint32_t elapsed = held - 200;
        hal::ledFx(hal::LED_FEEDBACK, {desk::Fx::Progress, desk::kLedAccent, desk::kLvlMax,
            0, (uint16_t)(elapsed >= end - 200 ? 32768 : elapsed * 32768 / (end - 200)), 0, 0, 0});
        s_hold_progress = true;
    } else if (s_hold_progress) {
        hal::ledFx(hal::LED_FEEDBACK, {desk::Fx::Off, {}, 0, 0, 0, 0, 0, 0});
        s_hold_progress = false;
    }
}

void drawOverlays(Arduino_GFX *g, uint32_t now) {
    // exit progress while B is held in an app
    if (top() && top()->isApp() && s_g[1].held() && !s_g[1].longFired()) {
        const uint32_t h = s_g[1].heldFor(now);
        if (h > 250) {
            const int w = (int)min<uint32_t>(128, (h - 250) * 128 / (kAppExitMs - 250));
            if (s_set.led_max > 0) {
                g->fillRect(0, 0, w, 2, col::ACCENT);
            } else {
                g->fillRect(0, 0, 128, 12, col::BG);
                g->fillRect(0, 10, w, 2, col::BAD);
                text(g, "HOLD B TO EXIT", 22, 2, col::TEXT);
            }
        }
    }
    if (s_pair_overlay) {
        char code[7];
        uint32_t left = 0;
        if (sys::authPairingCode(code, now, &left)) {
            g->fillRoundRect(8, 30, 112, 64, 6, col::CARD);
            g->drawRoundRect(8, 30, 112, 64, 6, col::ACCENT);
            textCenter(g, "PAIR CODE", 36, col::MUTED);
            textCenter(g, code, 52, col::ACCENT, 3);
            char t[24];
            snprintf(t, sizeof(t), "%us left", (unsigned)(left / 1000));
            textCenter(g, t, 80, col::MUTED);
        } else {
            s_pair_overlay = false;
        }
    }
    if (s_toast[0] && (int32_t)(s_toast_until - now) > 0) {
        const int w = (int)strlen(s_toast) * 6 + 8;
        const int x = (128 - w) / 2;
        g->fillRoundRect(x, 100, w, 14, 4, col::LINE);
        text(g, s_toast, x + 4, 103, col::TEXT);
    } else {
        s_toast[0] = 0;
    }
}

bool overlaysActive(uint32_t now) {
    return s_pair_overlay || (s_toast[0] && (int32_t)(s_toast_until - now) > 0) ||
           (top() && top()->isApp() && s_g[1].held());
}

void updateSystemLeds() {
    Screen *s = top();
    if (!s || s->isApp()) return;
    hal::ledActive(hal::LED_APP, false);
    hal::ledActive(hal::LED_SYSTEM, true);
    hal::ledClear(hal::LED_SYSTEM);
    const auto install = sys::installActivity();
    const auto catalog = sys::catalogView();
    const bool downloading = catalog.busy && catalog.job_id[0] && catalog.job_total;
    const uint32_t total = downloading ? catalog.job_total : install.busy ? install.total : 0;
    const uint32_t got = downloading ? catalog.job_got : install.got;
    if (total || install.busy || catalog.busy) {
        const uint16_t frac = !total ? 0 : got >= total ? 32768 : (uint64_t)got * 32768 / total;
        hal::ledFx(hal::LED_SYSTEM, {total ? desk::Fx::Progress : desk::Fx::Busy,
            desk::kLedSelect, desk::kLvlFocus, 0, frac, 1000, 0, 0});
        return;
    }
    desk::FxSpec fx{};
    if (s->ledFx(&fx, millis())) { hal::ledFx(hal::LED_SYSTEM, fx); return; }
    const int slot = s->ledSlot();
    if (slot >= 0) hal::ledFx(hal::LED_SYSTEM, {desk::Fx::Marker, desk::kLedSelect, desk::kLvlFocus,
        (uint8_t)(slot % 8), 0, 0, 0, 0});
}
}  // namespace

void begin() {
    s_set = sys::settingsGet();
    applyBacklight();
    hal::ledsMax(s_set.led_max);
    s_last_input = millis();
}

void applySettings() {
    s_set = sys::settingsGet();
    applyBacklight();
    hal::ledsMax(s_set.led_max);
    hal::ledsDim(s_dimmed ? s_set.dim_level : 1, s_dimmed ? s_set.brightness : 1);
    s_dirty = true;
}

Screen *top() { return s_depth ? s_stack[s_depth - 1] : nullptr; }

void push(Screen *s) {
    if (!s) return;
    if (s_depth == kStackMax) {  // drop the oldest non-root screen
        Screen *old = s_stack[1];
        old->leave();
        delete old;
        memmove(&s_stack[1], &s_stack[2], sizeof(Screen *) * (kStackMax - 2));
        --s_depth;
    }
    if (top()) top()->leave();
    s_stack[s_depth++] = s;
    s->enter();
    for (auto &g : s_g) g.swallow();  // a press that opened this screen must not act on it
    updateSystemLeds();
    s_dirty = true;
}

void pop() {
    if (s_depth <= 1) return;
    Screen *s = s_stack[--s_depth];
    s->leave();
    delete s;
    top()->enter();
    for (auto &g : s_g) g.swallow();
    updateSystemLeds();
    s_dirty = true;
}

void replace(Screen *s) {
    if (s_depth <= 1) {
        push(s);
        return;
    }
    Screen *old = s_stack[--s_depth];
    old->leave();
    delete old;
    s_stack[s_depth++] = s;
    s->enter();
    for (auto &g : s_g) g.swallow();
    updateSystemLeds();
    s_dirty = true;
}

void home() {
    while (s_depth > 1) pop();
}

void dirty() { s_dirty = true; }

void toast(const char *t, uint32_t ms) {
    snprintf(s_toast, sizeof(s_toast), "%.20s", t);
    s_toast_until = millis() + ms;
    s_dirty = true;
}

void showPairCode() {
    s_pair_overlay = true;
    wake();
    s_dirty = true;
}

void wake() {
    s_last_input = millis();
    setDimmed(false);
}

bool dimmed() { return s_dimmed; }

void injectKey(char key, char kind) {
    const uint8_t k = key == 'a' ? hal::KEY_A : hal::KEY_B;
    switch (kind) {
        case 'd': hal::buttonsInject(k, true); break;
        case 'u': hal::buttonsInject(k, false); break;
        case 'c':
            hal::buttonsInject(k, true);
            hal::buttonsInject(k, false);
            break;
        case 'l':  // hold past every long threshold; loop() releases it
            hal::buttonsInject(k, true);
            s_release_at[k] = millis() + 1150;
            break;
    }
}

void loop(uint32_t now) {
    for (uint8_t k = 0; k < 2; ++k)
        if (s_release_at[k] && (int32_t)(now - s_release_at[k]) >= 0) {
            s_release_at[k] = 0;
            hal::buttonsInject(k, false);
        }
    handleEdges(now);
    updateHoldLeds(millis());
    static uint32_t install_seq = 0;
    const auto install = sys::installActivity();
    if (install.seq != install_seq) {
        install_seq = install.seq;
        if (top() && top()->isApp()) {
            Serial.printf("[LED] install result ok=%d (app foreground, not shown)\n", install.last_ok);
        } else {
            hal::ledFlash(hal::LED_FEEDBACK, {desk::Fx::Flash,
                install.last_ok ? desk::kLedOk : desk::kLedBad, desk::kLvlMax, 0, 0, 0, 2, millis()});
        }
    }
    Screen *s = top();
    if (!s) return;
    // idle dimming (apps and the timer count as activity only through key presses)
    // signed: wake() may store a millis() newer than this loop's `now`
    if (s_set.dim_after_s && !s_dimmed && (int32_t)(now - s_last_input) > (int32_t)s_set.dim_after_s * 1000)
        setDimmed(true);

    s->tick(now);
    s = top();  // tick may change the screen
    if (s && !s->isApp()) updateSystemLeds();
    Arduino_GFX *g = hal::gfx();
    if (s->isApp()) {
        bool draw = false;
        if (app::frameDue(now)) {
            app::runFrame(now);
            draw = true;
        }
        if (!draw && (s_dirty || overlaysActive(now)) && now - s_last_render >= 33) draw = true;
        if (draw) {
            drawOverlays(g, now);
            hal::flush();
            app::noteFlush(hal::lastFlushUs());
            s_last_render = now;
            s_dirty = false;
        }
        return;
    }
    const uint32_t refresh = s->refreshMs();
    const bool periodic = refresh && now - s_last_render >= refresh;
    const bool anim = overlaysActive(now) && now - s_last_render >= 100;
    if (s_dirty || periodic || anim) {
        s->render(g, now);
        drawOverlays(g, now);
        hal::flush();
        s_last_render = now;
        s_dirty = false;
    }
}

// ---------------------------------------------------------------- helpers

void text(Arduino_GFX *g, const char *s, int x, int y, uint16_t c, int size) {
    g->setTextWrap(false);
    g->setTextSize(size);
    g->setTextColor(c);
    g->setCursor(x, y);
    g->print(s);
}

void textCenter(Arduino_GFX *g, const char *s, int y, uint16_t c, int size) {
    text(g, s, (128 - (int)strlen(s) * 6 * size) / 2, y, c, size);
}

int textWrap(Arduino_GFX *g, const char *s, int x, int y, int cols, int max_lines, uint16_t c) {
    int lines = 0;
    char buf[32];
    while (*s && lines < max_lines) {
        while (*s == ' ') ++s;
        int n = (int)strlen(s);
        if (n > cols) {
            n = cols;
            for (int i = cols; i > cols / 2; --i)
                if (s[i] == ' ') {
                    n = i;
                    break;
                }
        }
        const int nl = (int)(strchr(s, '\n') ? strchr(s, '\n') - s : n);
        if (nl < n) n = nl;
        snprintf(buf, sizeof(buf), "%.*s", n < (int)sizeof(buf) - 1 ? n : (int)sizeof(buf) - 1, s);
        text(g, buf, x, y + lines * 10, c);
        s += n;
        if (*s == '\n') ++s;
        ++lines;
    }
    return lines;
}

void drawHeader(Arduino_GFX *g, const char *title) {
    g->fillRect(0, 0, 128, 13, col::CARD);
    text(g, title, 3, 3, col::ACCENT);
    struct tm t;
    char clock[8] = "--:--";
    if (sys::clockLocal(&t)) snprintf(clock, sizeof(clock), "%02d:%02d", t.tm_hour, t.tm_min);
    text(g, clock, 128 - 3 - 30 - 8, 3, col::MUTED);
    const sys::NetStatus n = sys::netStatus();
    const uint16_t dot = n.state == sys::NetState::Connected ? col::OK
                         : n.ap_on                         ? col::ACCENT
                                                           : col::BAD;
    g->fillCircle(123, 6, 2, dot);
}

void drawFooter(Arduino_GFX *g, const char *hint) {
    g->fillRect(0, 117, 128, 11, col::BG);
    textCenter(g, hint, 119, col::MUTED);
}

void drawList(Arduino_GFX *g, const char *const *rows, const char *const *right, int n, int sel, int y0,
              int visible) {
    int first = sel - visible / 2;
    if (first > n - visible) first = n - visible;
    if (first < 0) first = 0;
    for (int i = 0; i < visible && first + i < n; ++i) {
        const int idx = first + i;
        const int y = y0 + i * 20;
        const bool on = idx == sel;
        g->fillRoundRect(2, y, 124, 18, 4, on ? col::LINE : col::BG);
        if (on) g->drawRoundRect(2, y, 124, 18, 4, col::ACCENT);
        text(g, rows[idx], 7, y + 5, on ? col::TEXT : col::MUTED);
        if (right && right[idx]) text(g, right[idx], 122 - (int)strlen(right[idx]) * 6, y + 5, col::MUTED);
    }
    if (n > visible) {  // scroll indicator
        const int h = 20 * visible;
        const int bar = max(6, h * visible / n);
        const int pos = (h - bar) * first / max(1, n - visible);
        g->fillRect(126, y0 + pos, 2, bar, col::LINE);
    }
}

}  // namespace ui
