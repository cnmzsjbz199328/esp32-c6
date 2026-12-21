#include "ui.h"

#include <Arduino.h>
#include <esp_sleep.h>
#include <driver/gpio.h>
#include <soc/io_mux_reg.h>
#include <soc/usb_serial_jtag_reg.h>
#include <soc/usb_serial_jtag_struct.h>
#include <string.h>

#include "../app/host.h"
#include "../core/gesture.h"
#include "../core/idle_power.h"
#include "../hal/board.h"
#include "../sys/timer.h"
#include "../hal/buttons.h"
#include "../hal/display.h"
#include "../hal/leds.h"
#include "../sys/auth.h"
#include "../sys/appsvc.h"
#include "../sys/catalog.h"
#include "../sys/clock.h"
#include "../sys/coop_link.h"
#include "../sys/net.h"
#include "../sys/settings.h"
#include "screens.h"
#include "ui_power.h"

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
bool s_sleep_wake_pending = false;
bool s_power_test = false;          // forced diagnostic sleep with a timer wake
bool s_usb_idle_test = false;       // accelerated idle test: the USB host does not keep the screen on
bool s_usb_keep_lit = false;        // a USB host is holding the screen on (logged on change)
uint32_t s_power_test_wake_s = 2;
uint32_t s_usb_seen = 0;            // last time the USB host sent SOF (HWCDC::isPlugged)
bool s_usb_hold_logged = false;
uint32_t s_wake_at = 0, s_wake_lit_ms = 0;
uint32_t s_sleep_count = 0;
int s_sleep_result = -1, s_sleep_cause = 0;
desk::IdleStage s_idle_stage = desk::IdleStage::Awake;
bool s_swallow_next_release[2] = {false, false};
sys::Settings s_set;
uint32_t s_release_at[2] = {0, 0};  // injected long presses

void updateSystemLeds();

void applyBacklight() { hal::backlight(s_dimmed ? 0 : s_set.brightness); }

void setDimmed(bool d) {
    if (s_dimmed == d) return;
    s_dimmed = d;
    s_dirty = true;
    if (!d) {
        // Waking: light the LED flash at once (respects led_max), then the
        // panel, whose sleep-out blocks 120 ms, then the backlight.
        hal::ledsDim(1, 1);
        hal::ledFlash(hal::LED_FEEDBACK, {desk::Fx::Flash, desk::kLedSelect, desk::kLvlDim, 0, 0, 0, 1, millis()});
        hal::ledsShow(millis());
        hal::displaySleep(false);
        applyBacklight();
    } else {
        hal::displaySleep(true);
        applyBacklight();
        hal::ledsDim(0, 1);
    }
    Serial.printf("[UI] %s: backlight %d%%\n", d ? "screen off" : "wake", d ? 0 : s_set.brightness);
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

// Native game screens: A down/up and B click; B long arrives after kAppExitMs.
void routeRaw(uint8_t key, uint8_t ev, uint32_t t) {
    if (key == hal::KEY_A) {
        if (ev & desk::Gesture::DOWN) deliver(Key::A, Ev::Down, t);
        if (ev & desk::Gesture::UP) deliver(Key::A, Ev::Up, t);
    } else {
        if (ev & desk::Gesture::CLICK) deliver(Key::B, Ev::Click, t);
        if (ev & desk::Gesture::LONG) deliver(Key::B, Ev::Long, t);
    }
}

void handleEdges(uint32_t now) {
    hal::BtnEdge e;
    const bool app_top = top() && top()->isApp();
    const bool raw_top = !app_top && top() && top()->rawKeys();
    while (hal::buttonsPop(&e)) {
        if (!e.injected) hal::ledDebugStop();
        s_last_input = now;
        s_power_test = false;
        s_usb_idle_test = false;
        if (s_dimmed && e.injected) setDimmed(false);  // remote keys wake and act
        if ((s_dimmed || s_sleep_wake_pending) && !e.injected) {
            s_sleep_wake_pending = false;  // a physical first press only wakes the screen
            setDimmed(false);
            if (e.down) {
                s_swallow_next_release[e.key] = true;
                s_g[e.key].onDown(e.t_ms);
                s_g[e.key].swallow();
                Serial.printf("[key] %s down (wake only)\n", e.key == hal::KEY_A ? "A" : "B");
            }
            continue;
        }
        const uint32_t lim = ((app_top || raw_top) && e.key == hal::KEY_B) ? kAppExitMs : kSysLongMs;
        if (!e.down) {
            // A slow loop can see the release after the long threshold passed:
            // judge the long press by the release's edge time, before the release.
            const uint8_t lp = s_g[e.key].poll(e.t_ms, lim);
            if (lp) {
                Serial.printf("[key] %s long\n", e.key == hal::KEY_A ? "A" : "B");
                if (app_top) routeApp(e.key, lp, e.t_ms, e.measurement);
                else if (raw_top) routeRaw(e.key, lp, e.t_ms);
                else deliver(e.key == hal::KEY_A ? Key::A : Key::B, Ev::Long, e.t_ms);
                if (top() && (top()->isApp() != app_top || (!top()->rawKeys() && raw_top))) {  // the long press left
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
        else if (raw_top) routeRaw(e.key, ev, e.t_ms);
        else if (ev & desk::Gesture::CLICK) deliver(e.key == hal::KEY_A ? Key::A : Key::B, Ev::Click, e.t_ms);
    }
    // long presses
    for (uint8_t k = 0; k < 2; ++k) {
        const uint32_t lim = ((app_top || raw_top) && k == hal::KEY_B) ? kAppExitMs : kSysLongMs;
        const uint8_t ev = s_g[k].poll(now, lim);
        if (!ev) continue;
        Serial.printf("[key] %s long\n", k == hal::KEY_A ? "A" : "B");
        if (app_top) routeApp(k, ev, now);
        else if (raw_top) routeRaw(k, ev, now);
        else deliver(k == hal::KEY_A ? Key::A : Key::B, Ev::Long, now);
    }
    if (app_top) app::setHeld(s_g[0].held(), s_g[1].held());
}

void updateHoldLeds(uint32_t now) {
    const bool app_top = top() && (top()->isApp() || top()->rawKeys());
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

bool holdPromptOnScreen() { return s_set.led_max == 0 && top() && (top()->isApp() || top()->rawKeys()); }

void drawOverlays(Arduino_GFX *g, uint32_t now) {
    // Exit progress while B is held in an app. With the LED ring on, only the
    // ring shows it (FEEDBACK layer, updateHoldLeds), as on system screens; the
    // screen prompt is the fallback for led_max 0 (user decision 2026-12-12).
    if (holdPromptOnScreen() && s_g[1].held() && !s_g[1].longFired()) {
        const uint32_t h = s_g[1].heldFor(now);
        if (h > 250) {
            const int w = (int)min<uint32_t>(128, (h - 250) * 128 / (kAppExitMs - 250));
            g->fillRect(0, 0, 128, 12, col::BG);
            g->fillRect(0, 10, w, 2, col::BAD);
            text(g, "HOLD B TO EXIT", 22, 2, col::TEXT);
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
           (holdPromptOnScreen() && s_g[1].held());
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
    hal::ledsDim(s_dimmed ? 0 : 1, 1);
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
    s_power_test = false;
    s_usb_idle_test = false;
    s_last_input = millis();
    setDimmed(false);
}

bool dimmed() { return s_dimmed; }

// Outputs that must keep driving through light sleep. The Arduino C6 build sets
// CONFIG_ESP_SLEEP_GPIO_RESET_WORKAROUND, which isolates every pad while asleep:
// LCD reset and chip select then float, the panel resets to display-off, and the
// wake shows a lit backlight over a black picture until the next reboot. The key
// pins stay isolated: they are the wake inputs. Bit i of the mask = entry i.
static const gpio_num_t kSleepDriven[] = {
    (gpio_num_t)DESK_LCD_RST, (gpio_num_t)DESK_LCD_CS, (gpio_num_t)DESK_LCD_DC,  (gpio_num_t)DESK_LCD_SCLK,
    (gpio_num_t)DESK_LCD_MOSI, (gpio_num_t)DESK_LCD_BL, (gpio_num_t)DESK_SD_CS, (gpio_num_t)DESK_LED_PIN};
static unsigned s_sleep_keep = 0xff;  // diagnostic override via :power-test keep
static void keepOutputsDrivenInSleep() {
    for (unsigned i = 0; i < sizeof(kSleepDriven) / sizeof(kSleepDriven[0]); ++i) {
        if (s_sleep_keep & (1u << i)) gpio_sleep_sel_dis(kSleepDriven[i]);
        else gpio_sleep_sel_en(kSleepDriven[i]);
    }
}
static unsigned sleepIsolatedMask() {
    unsigned m = 0;
    for (unsigned i = 0; i < sizeof(kSleepDriven) / sizeof(kSleepDriven[0]); ++i)
        if (REG_GET_BIT(IO_MUX_GPIO0_REG + kSleepDriven[i] * 4, SLP_SEL)) m |= 1u << i;
    return m;
}

static bool usbHostAttached() {
    // HWCDC::isPlugged() follows USB SOF frames and can flap for a few ms on a
    // healthy link, so a host counts as attached for 3 s after its last frame.
    if (HWCDC::isPlugged()) s_usb_seen = millis();
    return s_usb_seen && (int32_t)(millis() - s_usb_seen) < 3000;
}

// USB serial output can stall for good after a light sleep. The C6 has no USB
// Serial/JTAG light-sleep support, so IDF gates the peripheral while asleep; the
// host meanwhile sees a silent device and may reset and re-enumerate the port.
// The packet HWCDC had committed then loses its "write done": the chip reports
// the TX FIFO busy while the USB side holds nothing to send, so the host polls
// IN forever, HWCDC never gets IN_EMPTY, and only a reset used to recover (input
// still worked). Seen in about 1 of 4 forced sleeps with a Mac attached; one
// WR_DONE write cleared it with no reset (OpenOCD, 2026-12-15). Re-commit the
// FIFO when that exact state lasts 300 ms. A packet that merely waits for a host
// that is not reading shows IN endpoint state 2, not 1, and is left alone.
static uint32_t s_usj_stall_since = 0, s_usj_last_kick = 0, s_usj_kicks = 0;
static bool usjTxStalled() {
    return !USB_SERIAL_JTAG.ep1_conf.serial_in_ep_data_free && USB_SERIAL_JTAG.in_ep1_st.in_ep1_state == 1;
}
static void usjTxWatch(uint32_t now) {
    static uint32_t last_check = 0;
    if ((uint32_t)(now - last_check) < 100) return;
    last_check = now;
    if (!usjTxStalled() || !HWCDC::isPlugged()) {
        s_usj_stall_since = 0;
        return;
    }
    if (!s_usj_stall_since) s_usj_stall_since = now | 1;
    if ((uint32_t)(now - s_usj_stall_since) < 300) return;
    if (s_usj_last_kick && (uint32_t)(now - s_usj_last_kick) < 1000) return;
    if (!usjTxStalled()) return;
    USB_SERIAL_JTAG.ep1_conf.val = USB_SERIAL_JTAG_WR_DONE;
    s_usj_last_kick = now | 1;
    s_usj_stall_since = 0;
    ++s_usj_kicks;
    Serial.printf("[USB] serial output was stuck (host reset while asleep); re-committed, kicks=%u\n",
                  (unsigned)s_usj_kicks);
}

void powerStatus() {
    Serial.printf("[POWER] status stage=%u off=%d backlight=%d sleeps=%u result=%d cause=%d usb_host=%d "
                  "last_wake_lit_ms=%u sleep_isolated=0x%02x usj_kicks=%u usb_keep_lit=%d\n",
        (unsigned)s_idle_stage, s_dimmed, hal::backlightPercent(), s_sleep_count, s_sleep_result, s_sleep_cause,
        usbHostAttached(), (unsigned)s_wake_lit_ms, sleepIsolatedMask(), (unsigned)s_usj_kicks, (int)s_usb_keep_lit);
}
void powerTest(bool sleep) {
    if (sleep) { powerTestSleep(2); return; }
    if (!s_set.dim_after_s) { Serial.println("[POWER] disabled; set screen-off delay first"); return; }
    s_power_test = false;
    s_usb_idle_test = true;
    s_last_input = millis() - ((uint32_t)s_set.dim_after_s * 1000 - 5000);
    Serial.println("[POWER] accelerated test screen off");
}
void powerTestSleep(uint32_t wake_s) {
    if (!s_set.dim_after_s) { Serial.println("[POWER] disabled; set screen-off delay first"); return; }
    s_power_test = true;  // diagnostic: sleeps even with a USB host, timer wake
    s_power_test_wake_s = wake_s < 1 ? 1 : wake_s > 60 ? 60 : wake_s;
    s_last_input = millis() - ((uint32_t)s_set.dim_after_s * 1000 + 1790000);
    Serial.printf("[POWER] accelerated test sleep (%us timer wake; forced even with a USB host)\n",
                  (unsigned)s_power_test_wake_s);
}
void powerTestKeep(unsigned mask) {
    s_sleep_keep = mask & 0xff;
    Serial.printf("[POWER] sleep keep mask=0x%02x for the next light sleeps (diagnostic; 0xff again at boot)\n",
                  s_sleep_keep);
}
void powerTestIdleSleep() {
    if (!s_set.dim_after_s) { Serial.println("[POWER] disabled; set screen-off delay first"); return; }
    s_power_test = false;  // the normal policy path: no timer wake, USB host holds it off
    s_usb_idle_test = true;
    s_last_input = millis() - ((uint32_t)s_set.dim_after_s * 1000 + 1790000);
    Serial.println("[POWER] accelerated test idle-sleep (normal policy, no timer wake)");
}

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
    usjTxWatch(millis());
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
    // Alarm wakes once; timer/alarm and transfers prevent low-power suspension.
    static bool was_alarm = false;
    const bool alarm = sys::timerAlert();
    if (alarm && !was_alarm) wake();
    was_alarm = alarm;
    // A co-op run with a partner counts as activity; holding the radio (even while
    // searching) only blocks light sleep, which would cut the link.
    if (sys::coopKeepAwake()) s_last_input = millis();
    // A USB host keeps a lit screen on, as on common dev boards (only a computer
    // is visible, by its SOF frames; a bare charger is not). Losing it restarts
    // the idle clock, so a host that naps for a minute no longer drops a long-idle
    // board straight into light sleep. Its return does not light a dark screen: a
    // sleeping Mac resumes USB for its maintenance wakes about every 15 min, which
    // kept the screen lit most of the night (2026-12-15); a key lights it. The
    // accelerated idle tests opt out until the next key press.
    const bool usb_lit = !s_power_test && !s_usb_idle_test && usbHostAttached();
    if (usb_lit != s_usb_keep_lit) {
        s_usb_keep_lit = usb_lit;
        Serial.println(usb_lit ? "[POWER] USB host attached: a lit screen stays on"
                               : "[POWER] USB keep-on off (no host frames, or an idle test): idle timer runs");
    }
    if (usb_lit && !s_dimmed) s_last_input = millis();
    // A first press after a very short wake tap (shorter than the 25 ms debounce)
    // never produced an edge: do not swallow the next real press as well.
    if (s_sleep_wake_pending && (int32_t)(millis() - s_wake_at) > 150 && !hal::buttonRawHeld(hal::KEY_A) &&
        !hal::buttonRawHeld(hal::KEY_B)) {
        s_sleep_wake_pending = false;
        Serial.println("[POWER] wake press already released; next press acts");
    }
    const bool inhibit = sys::timerModel().state() == desk::Timer::State::Running || alarm ||
        install.busy || sys::catalogView().busy || s_g[0].held() || s_g[1].held() || sys::coopHoldsRadio();
    // With a USB host attached the board is on external power: light sleep saves
    // little and silences USB serial/flashing and Wi-Fi (the board then looks
    // dead). Keep the screen-off stage only. The forced diagnostic still sleeps.
    // The host also keeps a lit screen on (above); this hold covers a dark
    // screen with a host attached, and the accelerated idle test.
    const bool usb_hold = !s_power_test && usbHostAttached();
    if (!alarm && !inhibit && usb_hold &&
        desk::idleStage(millis(), s_last_input, s_set.dim_after_s, false) >= desk::IdleStage::SleepWarning) {
        if (!s_usb_hold_logged) Serial.println("[POWER] light sleep held off: USB host attached (screen off; "
                                               "CPU, USB serial and Wi-Fi stay up)");
        s_usb_hold_logged = true;
    } else if (!usb_hold) {
        s_usb_hold_logged = false;
    }
    const auto stage = alarm ? desk::IdleStage::Awake
                             : desk::idleStage(millis(), s_last_input, s_set.dim_after_s, inhibit || usb_hold);
    if (stage != s_idle_stage) {
        hal::ledFx(hal::LED_FEEDBACK, {desk::Fx::Off, {}, 0, 0, 0, 0, 0, 0});
        s_idle_stage = stage;
        Serial.printf("[POWER] stage=%u\n", (unsigned)stage);
    }
    const bool off = stage == desk::IdleStage::ScreenOff || stage == desk::IdleStage::SleepWarning || stage == desk::IdleStage::Sleep;
    setDimmed(off);
    const bool warn = stage == desk::IdleStage::ScreenWarning || stage == desk::IdleStage::SleepWarning;
    if (warn) {
        hal::ledsDim(1, 1);
        const uint32_t deadline = s_last_input + (uint32_t)s_set.dim_after_s * 1000 +
            (off ? 1800000 : 0);
        const uint32_t duration = off ? 10000 : 5000;
        const int32_t left = (int32_t)(deadline - millis());
        hal::ledFx(hal::LED_FEEDBACK, {desk::Fx::Progress, off ? desk::kLedAccent : desk::kLedSelect,
            desk::kLvlDim, 0, (uint16_t)(left <= 0 ? 0 : (uint32_t)left * 32768 / duration), 0, 0, 0});
    } else hal::ledsDim(off ? 0 : 1, 1);
    if (stage == desk::IdleStage::Sleep) {
        // These pins support light-sleep wake, but are not C6 RTC deep-sleep pins.
        gpio_wakeup_enable((gpio_num_t)DESK_BTN_BOOT, GPIO_INTR_LOW_LEVEL);
        gpio_wakeup_enable((gpio_num_t)DESK_BTN_PLUS, GPIO_INTR_LOW_LEVEL);
        const esp_err_t armed = esp_sleep_enable_gpio_wakeup();
        if (armed == ESP_OK) {
            sys::netSuspend();
            hal::ledsShow(millis());
            keepOutputsDrivenInSleep();
            Serial.println("[POWER] light sleep; BOOT/PLUS to wake");
            // Let a reading host fetch the line: it was often cut before its newline.
            // Bounded (~100 ms) when a host stops reading; immediate with no host.
            Serial.flush();
            delay(2);
            if (s_power_test) esp_sleep_enable_timer_wakeup((uint64_t)s_power_test_wake_s * 1000000);
            const esp_err_t result = esp_light_sleep_start();
            s_wake_at = millis();
            ++s_sleep_count;
            s_sleep_result = result;
            s_sleep_cause = esp_sleep_get_wakeup_cause();
            s_sleep_wake_pending = result == ESP_OK && esp_sleep_get_wakeup_cause() == ESP_SLEEP_WAKEUP_GPIO;
            if (s_power_test) esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_TIMER);
            s_power_test = false;
            esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_GPIO);
            gpio_wakeup_disable((gpio_num_t)DESK_BTN_BOOT);
            gpio_wakeup_disable((gpio_num_t)DESK_BTN_PLUS);
            // Visible feedback before the network: Wi-Fi start-up can take a while.
            wake();
            s_wake_lit_ms = millis() - s_wake_at;
            sys::netResume();
            Serial.printf("[POWER] resumed result=%d cause=%d; LED at +0 ms, screen lit +%u ms, Wi-Fi resume "
                          "started +%u ms\n", result, esp_sleep_get_wakeup_cause(), (unsigned)s_wake_lit_ms,
                          (unsigned)(millis() - s_wake_at));
        } else {
            Serial.printf("[POWER] wake setup failed=%d\n", armed);
            // The first debounced physical press is consumed even if it arrives next loop.
            wake();
        }
        return;
    }

    s->tick(now);
    s = top();  // tick may change the screen
    if (s && !s->isApp()) updateSystemLeds();
    if (s_dimmed) return;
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
