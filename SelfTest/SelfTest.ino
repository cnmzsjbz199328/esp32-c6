// SelfTest.ino -- hardware bring-up test with a graphical UI for the Waveshare
// ESP32-C6-LCD-0.85. Not part of the official Waveshare Example/ tree.
//
// This file only wires the layers together (docs/02_UI_REDESIGN_PLAN.md s.7):
//   hw_tests    the eight tests: measure + serial report, never draw
//   st_model    pure page/focus/animation state (host-tested, test/)
//   input       debounce + click/long-press (host-tested)
//   ui_render   Scan / Overview / Detail pages into a 32 KB canvas
//   led_mirror  the 8-LED ring mirrors the on-screen ring
// Test design (PASS/WARN/FAIL, I2C scan, idle keys, LED sweep, SD mount) is
// adapted from the ESP32-S3-LCD-0.85 BSP; hardware details are this board's
// own (pins.h). Layering and the device smoke test follow
// Waveshare-wulu/desk-buddy. Bench facts this relies on (01 doc, 2026-12-06):
// LCD SPI 40 MHz (V7), LED 0 at 9 o'clock clockwise (V5), 5 kHz backlight (V6).
//
// Keys: BOOT click = next, BOOT long = previous, PLUS click = open / card
// action, PLUS long = back (on Overview: run all tests again).
// Serial (115200): n p e b = the same four events, 0-7 = open card k,
// o = back to Overview (never reruns), s = screenshot, r = rerun,
// t = device smoke test, u = UI timing + heap, d = dim now, h = help.
// After 60 s idle the backlight dims to 25 %; the next key press only wakes.
//
// Board settings (Arduino IDE / arduino-cli), matching the official repo's
// Example/Arduino/ESP32-C6-LCD-0.85-Arduino-Setting.png:
//   esp32:esp32:esp32c6:CDCOnBoot=cdc,FlashSize=8M,PartitionScheme=default_8MB
// Requires the Library Manager GFX Library for Arduino (1.6.7) and FastLED,
// NOT the bundled Example/Arduino/libraries/ copies (see esp32-c6/CLAUDE.md).

#include <Arduino_GFX_Library.h>
#include <SPI.h>

#include "hw_tests.h"
#include "input.h"
#include "led_mirror.h"
#include "pins.h"
#include "st_model.h"
#include "ui_render.h"
#include "ui_theme.h"

static constexpr uint32_t kLcdSpiHz = 40000000;  // V7: 9.16 ms per frame, pattern clean

// On the shared SPI2 bus with the SD card -- see hw::spi_bus_begin() for the rules.
Arduino_DataBus *bus = new Arduino_HWSPI(PIN_LCD_DC, PIN_LCD_CS, PIN_SPI_SCLK, PIN_SPI_MOSI, PIN_SPI_MISO,
                                         &SPI, true /* shared bus: transaction per write */);
Arduino_GFX *gfx = new Arduino_ST7735(bus, PIN_LCD_RST, 0 /* rotation */, true /* IPS */,
                                      LCD_W, LCD_H, 2 /* col offset */, 3 /* row offset */);

static st::Model g_model;
static input::ButtonLogic g_boot, g_plus;
static bool g_gfx_ok = false;
static uint32_t g_last_frame_ms = 0;

// Frame timing, split by animated vs. static frames ('u' prints it).
struct FrameStats {
    uint32_t frames, sum_us, max_us;
};
static FrameStats g_anim_stats, g_static_stats;

static void mem_report(const char *stage) {
    Serial.printf("[MEM] %-18s free=%u max_alloc=%u min_free=%u\n", stage, (unsigned)ESP.getFreeHeap(),
                  (unsigned)ESP.getMaxAllocHeap(), (unsigned)ESP.getMinFreeHeap());
}

static void draw_frame(uint32_t now) {
    ui::render(g_model, hw::g_data, now);
    g_model.dirty = false;
    g_last_frame_ms = now;
    FrameStats &fs = g_model.animating ? g_anim_stats : g_static_stats;
    const uint32_t us = ui::last_frame_us();
    fs.frames++;
    fs.sum_us += us;
    if (us > fs.max_us) fs.max_us = us;
}

static void stats_report() {
    const FrameStats *all[2] = {&g_anim_stats, &g_static_stats};
    const char *names[2] = {"anim", "static"};
    for (int i = 0; i < 2; i++) {
        const FrameStats &f = *all[i];
        Serial.printf("[UIBENCH] %-6s frames=%lu avg_us=%lu max_us=%lu\n", names[i], (unsigned long)f.frames,
                      (unsigned long)(f.frames ? f.sum_us / f.frames : 0), (unsigned long)f.max_us);
    }
    mem_report("now");
}

// Keep the screen and LEDs alive while a test blocks the loop (Wi-Fi scan).
// Only the screenshot command is served here, so the Scan page can be captured.
static void pump_ui(uint32_t now) {
    led::update(g_model, now);
    if (now - g_last_frame_ms >= theme::kFrameMs) draw_frame(now);
    if (Serial.available() && Serial.peek() == 's') {
        Serial.read();
        ui::screenshot(Serial);
    }
}

static st::Status run_one(int slot) {
    switch (slot) {
        case hw::kLcd: return hw::test_lcd(g_gfx_ok, ui::has_canvas(), kLcdSpiHz);
        case hw::kLight: return hw::test_light();
        case hw::kAudio: return hw::test_audio();
        case hw::kKeys: return hw::test_keys();
        case hw::kSd: return hw::test_sd();
        case hw::kWifi: {
            hw::wifi_scan_start();  // a failed start shows up as a scan error in poll
            const uint32_t t0 = millis();
            st::Status s;
            while (!hw::wifi_scan_poll(&s, millis() - t0)) {
                pump_ui(millis());
                delay(5);
            }
            return s;
        }
        case hw::kBatt: return hw::test_battery();
        case hw::kLed: return hw::test_led();
        default: return st::Status::Fail;
    }
}

static void card_reset();
static bool wake(uint32_t now);

static void run_all_tests() {
    // A rerun can start from a card (serial 'r'): undo card state first, or a
    // Light card left at 0 % would keep the whole scan dark, and a pending
    // Wi-Fi rescan would later report the deleted results as a scan error.
    wake(millis());
    card_reset();
    ui::g_card.wifi_rescanning = false;
    Serial.println("\n=== ESP32-C6-LCD-0.85 SelfTest ===");
    hw::reset_data();
    st::scan_begin(g_model, millis());
    led::set_mode(led::Mode::Status);
    draw_frame(millis());
    for (int slot = 0; slot < st::kSlots; slot++) {
        st::test_started(g_model, slot, millis());
        pump_ui(millis());
        draw_frame(millis());
        const st::Status s = run_one(slot);
        st::test_finished(g_model, slot, s, millis());
        draw_frame(millis());
    }
    hw::print_summary();
}

// ---- detail cards (P2) ------------------------------------------------------------------

static uint32_t g_wifi_rescan_t0 = 0;
static uint32_t g_bat_next_ms = 0;
static bool g_bat_sampled = false;  // no sentinel value in g_bat_next_ms (it broke after ~24.9 days)

// Leaving or switching a card puts everything a card action changed back.
static void card_reset() {
    ui::CardState &c = ui::g_card;
    c.lcd_pattern = 0;
    if (c.light_level != 0) {
        c.light_level = 0;
        hw::backlight_set(ui::light_percent(0));
    }
    c.keys_test = false;
    c.boot_down = c.plus_down = false;
    c.boot_presses = c.plus_presses = 0;
    c.last_press_ms = 0;
    c.sd_retries = 0;
    c.bat_n = 0;
    g_bat_sampled = false;
    led::set_mode(led::Mode::Status);
}

static void card_action(int slot, uint32_t now) {
    ui::CardState &c = ui::g_card;
    switch (slot) {
        case hw::kLcd:
            c.lcd_pattern = (uint8_t)((c.lcd_pattern + 1) % ui::kLcdPatterns);
            Serial.printf("[UI] LCD pattern %u/%d\n", c.lcd_pattern + 1, ui::kLcdPatterns);
            break;
        case hw::kLight:
            c.light_level = (uint8_t)((c.light_level + 1) % ui::kLightLevels);
            hw::backlight_set(ui::light_percent(c.light_level));
            Serial.printf("[UI] backlight %d%%\n", ui::light_percent(c.light_level));
            break;
        case hw::kKeys:
            c.keys_test = true;
            c.keys_last_ms = now;
            c.boot_presses = c.plus_presses = 0;
            c.last_press_ms = 0;
            Serial.println("[UI] keys test mode on (10 s for the first press, then 5 s idle exits)");
            break;
        case hw::kSd:
            if (c.sd_retrying) break;
            // The same mount test as at boot (5 x 400 kHz, unchanged); no frames
            // are drawn while it runs because SD and LCD share SPI2.
            c.sd_retrying = true;
            draw_frame(now);
            Serial.println("[UI] SD retry");
            st::test_started(g_model, hw::kSd, now);
            st::test_finished(g_model, hw::kSd, hw::test_sd(), millis());
            c.sd_retrying = false;
            c.sd_retries++;
            break;
        case hw::kWifi:
            if (c.wifi_rescanning) break;
            Serial.println("[UI] Wi-Fi rescan");
            hw::wifi_scan_start();
            g_wifi_rescan_t0 = now;
            c.wifi_rescanning = true;
            st::test_started(g_model, hw::kWifi, now);
            break;
        case hw::kLed:
            led::next_mode();
            Serial.printf("[UI] LED mode %s\n", led::mode_name(led::mode()));
            break;
        default:  // Audio (I2S not tested, P3 skipped) and Batt have no action
            Serial.printf("[UI] %s card has no action\n", hw::ui_name(slot));
            break;
    }
    g_model.dirty = true;
}

// Background work for the cards; returns true while the open card animates.
static bool card_tick(uint32_t now) {
    ui::CardState &c = ui::g_card;
    if (c.wifi_rescanning) {
        st::Status s;
        if (hw::wifi_scan_poll(&s, now - g_wifi_rescan_t0)) {
            c.wifi_rescanning = false;
            st::test_finished(g_model, hw::kWifi, s, millis());
        }
    }
    const bool detail = g_model.page == st::Page::Detail;
    if (detail && g_model.focus == hw::kBatt && (!g_bat_sampled || (int32_t)(now - g_bat_next_ms) >= 0)) {
        g_bat_sampled = true;
        const int v = hw::battery_sample();
        hw::g_data.bat_raw = v;
        if (c.bat_n == ui::kBatHist) memmove(c.bat_hist, c.bat_hist + 1, sizeof(c.bat_hist) - sizeof(c.bat_hist[0]));
        else c.bat_n++;
        c.bat_hist[c.bat_n - 1] = (int16_t)v;
        g_bat_next_ms = now + 1000;  // at most 1 Hz (02 doc section 6.3)
        g_model.dirty = true;
    }
    // D8: 10 s to make the first press (5 s timed out in 3 of 4 bench tries),
    // then the planned 5 s of inactivity ends the test mode.
    const uint32_t keys_window = (c.boot_presses || c.plus_presses) ? ui::kKeysTestIdleMs : ui::kKeysTestFirstMs;
    if (c.keys_test && now - c.keys_last_ms >= keys_window) {
        c.keys_test = false;
        c.boot_down = c.plus_down = false;
        g_model.dirty = true;
        Serial.printf("[UI] keys test mode off after %lu ms idle (%u + %u presses)\n",
                      (unsigned long)(now - c.keys_last_ms), c.boot_presses, c.plus_presses);
    }
    for (int k = 0; k < st::kSlots; k++) c.led_slot_rgb[k] = led::slot_rgb(g_model, k, now);
    c.led_mode = (uint8_t)led::mode();
    c.led_modes = (uint8_t)led::Mode::kCount;
    c.led_mode_name = led::mode_name(led::mode());
    if (!detail) return false;
    return (g_model.focus == hw::kLed && led::mode() == led::Mode::Chase) ||
           (g_model.focus == hw::kWifi && c.wifi_rescanning) || (g_model.focus == hw::kKeys && c.keys_test);
}

// ---- events ----------------------------------------------------------------------

// A rerun waits until both keys are up: PLUS long fires while PLUS is still
// held, and the Keys test (4th) would otherwise read it as stuck (P1 review).
static bool g_rerun_pending = false;

static void handle_action(st::Action a) {
    switch (a) {
        case st::Action::RerunAll:
            g_rerun_pending = true;
            Serial.println("[UI] rerun when keys are released");
            break;
        case st::Action::OverviewShown:
            // The hold is the time the finished scan stays visible (02 s.5.1: 600 ms).
            Serial.printf("[UI] overview after %lu ms hold, focus %s\n",
                          (unsigned long)(millis() - g_model.scan_complete_ms), hw::ui_name(g_model.focus));
            break;
        case st::Action::CardOpened:
            card_reset();
            Serial.printf("[UI] card %s\n", hw::ui_name(g_model.focus));
            break;
        case st::Action::CardClosed:
            card_reset();
            Serial.println("[UI] overview");
            break;
        case st::Action::CardAction: card_action(g_model.focus, millis()); break;
        default: break;
    }
}

static void handle_event(st::Event e, uint32_t now) { handle_action(st::on_event(g_model, e, now)); }

static bool smoke_running();

// ---- idle dim (P4) -----------------------------------------------------------------------
// After 60 s without input the backlight drops to 25 % (a V6-verified level).
// While dimmed, the first key press only wakes the screen and is otherwise
// swallowed, so a press meant to "see the screen" never changes it
// (pattern from desk-buddy's power service). Serial input also wakes.
static constexpr uint32_t kIdleDimMs = 60000;
static constexpr int kIdleDimPercent = 25;
static uint32_t g_last_input_ms = 0;
static bool g_dimmed = false;
static int g_pre_dim_percent = 100;

static void note_input(uint32_t now) { g_last_input_ms = now; }

static bool wake(uint32_t now) {
    note_input(now);
    if (!g_dimmed) return false;
    g_dimmed = false;
    hw::backlight_set(g_pre_dim_percent);
    Serial.printf("[UI] wake: backlight %d%%\n", g_pre_dim_percent);
    return true;
}

static void dim_now(uint32_t now, const char *why) {
    if (g_dimmed || hw::g_data.bl_percent <= kIdleDimPercent) return;
    g_pre_dim_percent = hw::g_data.bl_percent;
    hw::backlight_set(kIdleDimPercent);
    g_dimmed = true;
    Serial.printf("[UI] %s after %lu ms: backlight %d%% -> %d%%\n", why, (unsigned long)(now - g_last_input_ms),
                  g_pre_dim_percent, kIdleDimPercent);
}

static void idle_tick(uint32_t now) {
    const ui::CardState &c = ui::g_card;
    // Things that are "busy" count as activity: tests, scripted runs, a
    // running rescan, the keys test.
    if (g_model.page == st::Page::Scan || smoke_running() || c.wifi_rescanning || c.keys_test) {
        if (!g_dimmed) note_input(now);
        return;
    }
    if (!g_dimmed && now - g_last_input_ms >= kIdleDimMs) dim_now(now, "idle");
}

static void poll_keys(uint32_t now) {
    struct K {
        input::ButtonLogic *b;
        input::Key key;
        uint8_t pin;
        const char *name;
        bool was;
        uint32_t down_ms;
        bool swallow;  // this press only woke the screen
    };
    static K keys[2] = {{&g_boot, input::Key::Boot, PIN_BTN_BOOT, "BOOT", false, 0, false},
                        {&g_plus, input::Key::Plus, PIN_BTN_PLUS, "PLUS", false, 0, false}};
    ui::CardState &c = ui::g_card;
    // Keys card test mode: the buttons are only displayed, never navigate,
    // which resolves "the keys both navigate and are under test" (02 s.5.3).
    const bool keys_test = c.keys_test && g_model.page == st::Page::Detail && g_model.focus == hw::kKeys;
    for (K &k : keys) {
        const input::Gesture g = k.b->update(digitalRead(k.pin) == LOW, now);
        bool swallow = k.swallow;
        if (k.b->pressed() != k.was) {  // debounced edges, as the old monitor printed
            k.was = k.b->pressed();
            Serial.printf("Btn %s %s\n", k.name, k.was ? "DOWN" : "UP");
            if (k.was) {
                if (wake(now)) swallow = k.swallow = true;
            } else {
                note_input(now);
                k.swallow = false;  // the gesture of this release (if any) is still swallowed
            }
            if (keys_test && !swallow) {
                const bool boot = k.key == input::Key::Boot;
                (boot ? c.boot_down : c.plus_down) = k.was;
                if (k.was) {
                    k.down_ms = now;
                } else {
                    (boot ? c.boot_presses : c.plus_presses)++;
                    c.last_press_ms = now - k.down_ms;
                }
                c.keys_last_ms = now;
                g_model.dirty = true;
            }
        }
        if (g != input::Gesture::None) {
            const bool ignore = smoke_running() || keys_test || swallow;
            Serial.printf("[key] %s %s%s\n", k.name, g == input::Gesture::Click ? "click" : "long",
                          swallow           ? " (wake only)"
                          : smoke_running() ? " (ignored: smoke test running)"
                          : keys_test       ? " (keys test mode)"
                                            : "");
            if (!ignore) handle_event(input::to_event(k.key, g), now);
        }
    }
}

// ---- device smoke test ('t') ----------------------------------------------------------
// Drives the UI through the same event path as the keys, checks page and
// focus after every step, and ends with "[SMOKE] END passed=N expected=N"
// (pattern from desk-buddy's DESK_BUDDY_DEVICE_SMOKE run).
struct SmokeStep {
    st::Event e;
    uint8_t burst;   // events injected at once (exercises the queue)
    st::Page page;   // expected page afterwards
    int8_t delta;    // expected focus change
};
static const SmokeStep kSmokeRound[] = {
    {st::Event::Next, 1, st::Page::Overview, 1}, {st::Event::Next, 1, st::Page::Overview, 1},
    {st::Event::Next, 1, st::Page::Overview, 1}, {st::Event::Next, 1, st::Page::Overview, 1},
    {st::Event::Next, 1, st::Page::Overview, 1}, {st::Event::Next, 1, st::Page::Overview, 1},
    {st::Event::Next, 1, st::Page::Overview, 1}, {st::Event::Next, 1, st::Page::Overview, 1},
    {st::Event::Next, 3, st::Page::Overview, 3}, {st::Event::Prev, 3, st::Page::Overview, -3},
    {st::Event::Prev, 1, st::Page::Overview, -1}, {st::Event::Prev, 1, st::Page::Overview, -1},
    {st::Event::Prev, 1, st::Page::Overview, -1}, {st::Event::Prev, 1, st::Page::Overview, -1},
    {st::Event::Prev, 1, st::Page::Overview, -1}, {st::Event::Prev, 1, st::Page::Overview, -1},
    {st::Event::Prev, 1, st::Page::Overview, -1}, {st::Event::Prev, 1, st::Page::Overview, -1},
    {st::Event::Enter, 1, st::Page::Detail, 0},   {st::Event::Next, 1, st::Page::Detail, 1},
    {st::Event::Next, 1, st::Page::Detail, 1},    {st::Event::Next, 1, st::Page::Detail, 1},
    {st::Event::Next, 1, st::Page::Detail, 1},    {st::Event::Next, 1, st::Page::Detail, 1},
    {st::Event::Next, 1, st::Page::Detail, 1},    {st::Event::Next, 1, st::Page::Detail, 1},
    {st::Event::Next, 1, st::Page::Detail, 1},    {st::Event::Prev, 1, st::Page::Detail, -1},
    {st::Event::Next, 1, st::Page::Detail, 1},    {st::Event::Back, 1, st::Page::Overview, 0},
};
static constexpr int kSmokeSteps = sizeof(kSmokeRound) / sizeof(kSmokeRound[0]);
static constexpr int kSmokeRounds = 4;

static struct {
    bool active, waiting;
    int index, passed;
    uint8_t focus_before;
    uint32_t started_ms;
} g_smoke;

static bool smoke_running() { return g_smoke.active; }

static void smoke_start(uint32_t now) {
    if (g_model.page != st::Page::Overview) {
        Serial.println("[SMOKE] start from the Overview page (press b to go back)");
        return;
    }
    g_smoke = {};
    g_smoke.active = true;
    g_smoke.started_ms = now;
    g_anim_stats = {};
    g_static_stats = {};
    Serial.printf("[SMOKE] BEGIN rounds=%d steps=%d\n", kSmokeRounds, kSmokeRounds * kSmokeSteps);
}

static void smoke_step(uint32_t now) {
    if (!g_smoke.active || !st::settled(g_model) || g_model.dirty) return;  // let the frame land first
    const int total = kSmokeRounds * kSmokeSteps;
    if (g_smoke.waiting) {
        const SmokeStep &s = kSmokeRound[g_smoke.index % kSmokeSteps];
        const uint8_t want = (uint8_t)((g_smoke.focus_before + st::kSlots * 4 + s.delta) % st::kSlots);
        if (g_model.page == s.page && g_model.focus == want) {
            g_smoke.passed++;
        } else {
            Serial.printf("[SMOKE] FAIL step %d: page=%d focus=%d, want page=%d focus=%d\n", g_smoke.index,
                          (int)g_model.page, g_model.focus, (int)s.page, want);
        }
        g_smoke.waiting = false;
        g_smoke.index++;
    }
    if (g_smoke.index >= total) {
        g_smoke.active = false;
        Serial.printf("[SMOKE] END passed=%d expected=%d in %lu ms\n", g_smoke.passed, total,
                      (unsigned long)(now - g_smoke.started_ms));
        stats_report();
        return;
    }
    const SmokeStep &s = kSmokeRound[g_smoke.index % kSmokeSteps];
    g_smoke.focus_before = g_model.focus;
    for (int i = 0; i < s.burst; i++) handle_event(s.e, now);
    g_smoke.waiting = true;
}

// ---- serial commands -----------------------------------------------------------------

static void help() {
    Serial.println("[cmd] n=next p=prev e=enter b=back 0-7=open card o=overview s=screenshot r=rerun "
                   "t=smoke test u=UI timing+heap d=dim now h=help");
}

static void handle_serial(uint32_t now) {
    while (Serial.available()) {
        const int c = Serial.read();
        if (c != 'd' && c != 's' && c != 'u') wake(now);  // serial input wakes, and still runs
        switch (c) {
            case 'd': dim_now(now, "dim command"); break;
            case 'n': handle_event(st::Event::Next, now); break;
            case 'p': handle_event(st::Event::Prev, now); break;
            case 'e': handle_event(st::Event::Enter, now); break;
            case 'b': handle_event(st::Event::Back, now); break;
            case 's':
                if (g_model.dirty) draw_frame(now);  // shoot what is current
                ui::screenshot(Serial);
                break;
            case 'r': g_rerun_pending = true; break;
            case 'o': handle_action(st::to_overview(g_model)); break;
            case '0': case '1': case '2': case '3': case '4': case '5': case '6': case '7':
                handle_action(st::open_card(g_model, c - '0'));
                break;
            case 't': smoke_start(now); break;
            case 'u': stats_report(); break;
            case 'h': help(); break;
            default: break;
        }
    }
}

void setup(void) {
    Serial.begin(115200);
    delay(300);
    mem_report("boot");

    hw::spi_bus_begin();  // before gfx->begin(): the bus must come up with MISO=16
    g_gfx_ok = gfx->begin(kLcdSpiHz);
    if (!g_gfx_ok) Serial.println("gfx->begin() failed!");
    hw::backlight_begin();
    gfx->fillScreen(theme::kBg);
    const bool canvas_ok = ui::begin(gfx);
    mem_report(canvas_ok ? "after canvas" : "NO canvas");
    led::begin();

    st::init(g_model, canvas_ok);
    g_boot.init(digitalRead(PIN_BTN_BOOT) == LOW, millis());
    g_plus.init(digitalRead(PIN_BTN_PLUS) == LOW, millis());

    run_all_tests();
    mem_report("after tests");
    help();
}

void loop(void) {
    uint32_t now = millis();
    handle_serial(now);
    poll_keys(now);
    if (g_rerun_pending && !g_boot.pressed() && !g_plus.pressed()) {
        g_rerun_pending = false;
        run_all_tests();
    }
    // The calls above can block (rerun ~6 s, SD retry ~1 s): never tick or
    // pace frames with a time taken before them (P1 review, stale-now bug).
    now = millis();
    handle_action(st::tick(g_model, now));
    const bool card_live = card_tick(now);
    idle_tick(now);
    led::update(g_model, now);
    if (g_model.animating || card_live) {
        if (now - g_last_frame_ms >= theme::kFrameMs) draw_frame(now);
    } else if (g_model.dirty) {
        draw_frame(now);
    }
    smoke_step(now);
}
