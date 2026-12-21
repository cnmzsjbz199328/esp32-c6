// C6 Desk system firmware for the Waveshare ESP32-C6-LCD-0.85.
// Launcher, clock, timer, settings, app store and a sandboxed Lua runtime for
// installable mini-apps. See Desk/README.md and Desk/docs/.
//
// This file only wires the parts together; the loop task owns the display,
// the LED ring and the Lua VM. HTTP and network work run in their own tasks
// and talk to the loop through sys::bus.

#include <Arduino.h>
#include <esp_heap_caps.h>
#include <esp_ota_ops.h>
#include <esp_rtc_time.h>
#include <esp_timer.h>
#include <math.h>
#include <stdarg.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include "src/app/host.h"
#include "src/core/repo.h"
#include "src/core/sha256.h"
#include "src/core/float_math.h"
#include "src/hal/buttons.h"
#include "src/hal/display.h"
#include "src/hal/leds.h"
#include "src/sys/appsvc.h"
#include "src/sys/auth.h"
#include "src/sys/bus.h"
#include "src/sys/catalog.h"
#include "src/sys/clock.h"
#include "src/sys/coop_link.h"
#include "src/sys/ota.h"
#include "src/sys/timer.h"
#include "src/sys/net.h"
#include "src/sys/settings.h"
#include "src/sys/storage.h"
#include "src/sys/web.h"
#include "src/ui/screens.h"
#include "src/ui/ui.h"
#include "src/ui/ui_power.h"

// The Lua parser and nested pcalls need more than the default 8 KB; sized with
// LUAI_MAXCCALLS (24) at ~700-900 B per level, measured with tools/stack_probe.py.
SET_LOOP_TASK_STACK_SIZE(32 * 1024);

const char *sys::kFirmwareVersion = "0.1.0";

namespace {
uint32_t s_last_status = 0, s_last_mem = 0;
bool s_healthy = false;
bool s_reload_apps = false;
bool s_reset_failed = false;
char s_line[640];  // ":crx" carries up to 250 packet bytes as hex
size_t s_line_len = 0;
bool s_in_line = false;
// Boot timeline for ":power-status": a power-on happens before any host listens.
// RTC values are "since power" only after a power-on reset (a USB/JTAG chip
// reset does not clear the RTC timer); differences between stages always hold.
struct BootTimes { int reset; unsigned setup, led, lcd, ready; } s_boot = {};
void printBootTimes() {
    Serial.printf("[BOOT] reset=%d rtc_since_power_valid=%d setup=%u ms; after setup: first LED +%u ms, "
                  "first screen +%u ms, launcher +%u ms\n", s_boot.reset, s_boot.reset == ESP_RST_POWERON,
                  s_boot.setup, s_boot.led - s_boot.setup, s_boot.lcd - s_boot.setup, s_boot.ready - s_boot.setup);
}

void printMem(const char *tag) {
    Serial.printf("[MEM] %s free=%u max_alloc=%u min_free=%u loop_stack_free=%u\n", tag,
                  (unsigned)heap_caps_get_free_size(MALLOC_CAP_DEFAULT),
                  (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_DEFAULT),
                  (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_DEFAULT),
                  (unsigned)uxTaskGetStackHighWaterMark(nullptr));
}

void help() {
    Serial.println(
        "[help] keys: a/b click, A/B long, d/u = A down/up, D/U = B down/up\n"
        "[help] s screenshot, m memory, l list apps, p perf now, h help\n"
        "[help] :launch <id>  :stop  :home  :uninstall <id> [keep]  :addtoken <sha256hex>\n"
        "[help] :power-status  :power-test off|sleep [s]|idle-sleep (sleep: forced, timer wake 2s or s;\n"
        "[help]   idle-sleep: normal policy, no timer wake; a USB host keeps the board out of light sleep;\n"
        "[help]   keep <hex>: outputs driven through sleep, diagnostic, 0xff at boot)\n"
        "[help] :led  :ledfx <marker N|progress P|busy|flash ok|flash bad|alert|breathe|off>\n"
        "[help] :wifi <hexssid> <hexpass>  :panic  :hang (boot-guard tests)  :fs  :smoke (H3 self-check)\n"
        "[help] :coop open|practice|radio|serial|stop|status|invite <mac12>|accept|decline|level|swap|ready|autoplay on|off\n"
        "[help] :crx <mac12> <hex>  (co-op USB test link)");
}

void listApps() {
    for (int i = 0; i < ui::appsCount(); ++i) {
        const ui::AppEntry *a = ui::appAt(i);
        Serial.printf("[APPS] %s %s \"%s\" %s crashes=%u\n", a->id, a->version, a->name, a->category, a->crashes);
    }
    Serial.printf("[APPS] %d installed, fs %llu/%llu\n", ui::appsCount(), (unsigned long long)sys::fsUsed(),
                  (unsigned long long)sys::fsTotal());
}

// ":smoke" (H3): read-only device self-check plus one self-cleaning runtime
// cycle. Prints "[SMOKE] PASS|FAIL <name> <detail>" per check and
// "[SMOKE] END passed=N expected=N". Refuses to run while an app is open.
struct SmokeTally {
    int passed = 0, total = 0;
};

void smokeCheck(SmokeTally &t, const char *name, bool ok, const char *fmt, ...) {
    char detail[160];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(detail, sizeof(detail), fmt, ap);
    va_end(ap);
    ++t.total;
    t.passed += ok ? 1 : 0;
    Serial.printf("[SMOKE] %s %s %s\n", ok ? "PASS" : "FAIL", name, detail);
}

void smoke() {
    // The host is reading: block briefly instead of dropping result lines.
    Serial.setTxTimeoutMs(250);
    SmokeTally t;
    Serial.printf("[SMOKE] BEGIN fw=%s uptime_s=%lu\n", sys::kFirmwareVersion, (unsigned long)(millis() / 1000));

    const sys::BootInfo &bi = sys::bootInfo();
    smokeCheck(t, "boot", !bi.safe_mode && !s_reset_failed, "reset=%s streak=%u safe_mode=%d reset_failed=%d",
               bi.reason_name, bi.abnormal_streak, bi.safe_mode, s_reset_failed);

    const uint64_t fs_total = sys::fsTotal(), fs_free = sys::fsFree();
    smokeCheck(t, "appfs", fs_total > 0 && fs_free >= 64 * 1024, "total=%llu used=%llu free=%llu (need >= 65536 free)",
               (unsigned long long)fs_total, (unsigned long long)sys::fsUsed(), (unsigned long long)fs_free);

    const sys::Settings st = sys::settingsGet();
    smokeCheck(t, "settings", st.schema == 2 && st.brightness >= 5 && st.brightness <= 100 && st.tz[0],
               "schema=%u brightness=%u countdown_s=%u tz_name=%s", st.schema, st.brightness, st.countdown_s,
               st.tz_name);

    {
        desk::Manifest *m = new desk::Manifest();
        desk::AppMeta meta;
        char ver[2][24] = {"missing", "missing"};
        const char *ids[2] = {"desk.dino", "desk.plane"};
        bool ok = m != nullptr;
        for (int i = 0; i < 2 && m; ++i) {
            if (desk::repoLoad(sys::kFsRoot, ids[i], m, &meta)) snprintf(ver[i], sizeof(ver[i]), "%s", m->version);
            else ok = false;
        }
        delete m;
        smokeCheck(t, "builtins", ok, "desk.dino=%s desk.plane=%s", ver[0], ver[1]);
    }

    {
        // Launch a built-in game through the normal UI path, drive ~30 frames
        // here, leave with home() (the app screen's destructor stops the VM).
        const char *id = "desk.dino";
        if (sys::timerAlert()) {
            smokeCheck(t, "runtime", false, "timer alert open; acknowledge it before smoke");
        } else if (app::active()) {
            smokeCheck(t, "runtime", false, "app '%s' is open; exit it first", app::activeId());
        } else {
            ui::home();
            const uint32_t heap0 = heap_caps_get_free_size(MALLOC_CAP_DEFAULT);
            ui::launchApp(id);
            const bool started = app::active() && app::runtime().state() == rt::State::Running;
            int frames = 0;
            const uint32_t t0 = millis();
            while (started && frames < 30 && millis() - t0 < 5000 &&
                   app::runtime().state() == rt::State::Running) {
                const uint32_t now = millis();
                if (app::frameDue(now)) {
                    app::runFrame(now);
                    hal::flush();
                    ++frames;
                }
                vTaskDelay(1);
            }
            const uint32_t ms = millis() - t0;
            const bool ran = started && frames == 30 && app::runtime().state() == rt::State::Running;
            const uint32_t peak = app::runtime().stats().mem_peak;
            ui::home();
            // A failed VM is not "active", so the screen destructor leaves it; clean up here.
            if (app::runtime().state() != rt::State::Idle) app::stop("smoke cleanup");
            const bool stopped = !app::active() && app::runtime().state() == rt::State::Idle;
            const uint32_t heap1 = heap_caps_get_free_size(MALLOC_CAP_DEFAULT);
            const int32_t delta = (int32_t)heap1 - (int32_t)heap0;
            smokeCheck(t, "runtime", ran && stopped && delta >= -1024 && delta <= 1024,
                       "%s started=%d frames=%d in %lu ms lua_peak=%u stopped=%d heap %u -> %u (%+ld, limit +-1024)",
                       id, started, frames, (unsigned long)ms, (unsigned)peak, stopped, (unsigned)heap0,
                       (unsigned)heap1, (long)delta);
            ui::dirty();
        }
    }

    {
        char tj[200];
        sys::timerStatus(tj, sizeof(tj));
        const char *s = strstr(tj, "\"state\":\"");
        char state[16] = "?";
        if (s) {
            s += 9;
            size_t n = 0;
            while (s[n] && s[n] != '"' && n < sizeof(state) - 1) ++n;
            memcpy(state, s, n);
            state[n] = 0;
        }
        smokeCheck(t, "timer", s != nullptr, "state=%s", state);
    }

    const sys::NetStatus n = sys::netStatus();
    smokeCheck(t, "wifi", n.state == sys::NetState::Connected && n.ip[0], "state=%s ip=%s rssi=%d ap=%s",
               sys::netStateName(n.state), n.ip, n.rssi, n.ap_on ? "on" : "off");

    smokeCheck(t, "web", sys::webRunning(), "http server %s", sys::webRunning() ? "listening on :80" : "not started");

    const sys::CatalogView cv = sys::catalogView();
    smokeCheck(t, "catalog", sys::catalogRunning(), "service=%s configured=%d verified=%d busy=%d",
               sys::catalogRunning() ? "running" : "off", cv.configured, cv.verified, cv.busy);

    // "undefined" = image written over USB (esptool), not by OTA: nothing is
    // pending and the bootloader will not roll it back. Pending/invalid fail.
    const char *ota_state = sys::otaRunningState();
    smokeCheck(t, "ota", !strcmp(ota_state, "valid") || !strcmp(ota_state, "undefined"), "slot=%s state=%s",
               sys::otaRunningSlot(), ota_state);

    const uint32_t free_now = heap_caps_get_free_size(MALLOC_CAP_DEFAULT);
    const uint32_t max_alloc = heap_caps_get_largest_free_block(MALLOC_CAP_DEFAULT);
    const uint32_t min_free = heap_caps_get_minimum_free_size(MALLOC_CAP_DEFAULT);
    smokeCheck(t, "heap", free_now >= 60 * 1024 && max_alloc >= 32 * 1024 && min_free >= 60 * 1024,
               "free=%u max_alloc=%u min_free=%u (need free/min_free >= 61440, max_alloc >= 32768)",
               (unsigned)free_now, (unsigned)max_alloc, (unsigned)min_free);

    Serial.printf("[SMOKE] END passed=%d expected=%d\n", t.passed, t.total);
    Serial.flush();
    Serial.setTxTimeoutMs(0);
}

bool parseMac(const char *s, coop::Mac *m) { return strlen(s) == 12 && desk::fromHex(s, m->b, 6); }

// ":coop ..." (USB test hooks; the device screen is the normal way in).
void coopCommand(char *arg) {
    char *rest = strchr(arg, ' ');
    if (rest) *rest++ = 0;
    const uint32_t now = millis();
    coop::Session &s = sys::coopSession();
    const int start = !strcmp(arg, "open") ? 0 : !strcmp(arg, "practice") ? 1 : !strcmp(arg, "radio") ? 2
                      : !strcmp(arg, "serial") ? 3 : -1;
    if (start >= 0) {
        if (sys::timerAlert() || app::active()) {
            Serial.println("[COOP] busy: close the app / alert first");
            return;
        }
        ui::home();
        ui::push(ui::makeCoop(start));
    } else if (!strcmp(arg, "stop")) {
        sys::coopStop("serial :coop stop");
    } else if (!strcmp(arg, "status")) {
        sys::coopStatus();
    } else if (!strcmp(arg, "invite") && rest) {
        coop::Mac m;
        Serial.printf("[COOP] invite %s\n", parseMac(rest, &m) && s.invite(m, now) ? "sent" : "refused");
    } else if (!strcmp(arg, "autoplay") && rest) {
        sys::coopAutoplay(!strcmp(rest, "on"));
    } else if (!strcmp(arg, "level")) {
        s.lobbyLevel(now);
    } else if (!strcmp(arg, "swap")) {
        s.lobbySwap(now);
    } else if (!strcmp(arg, "ready")) {
        s.lobbyReady(now);
    } else if (!strcmp(arg, "accept") || !strcmp(arg, "decline")) {
        s.answerInvite(!strcmp(arg, "accept"), now);
    } else {
        Serial.println("[COOP] usage: :coop open|practice|radio|serial|stop|status|invite <mac12>|accept|decline|level|swap|ready|autoplay on|off");
    }
    sys::coopUserInput(now);
    ui::dirty();
}

void lineCommand(char *cmd) {
    char *arg = strchr(cmd, ' ');
    if (arg) *arg++ = 0;
    if (strcmp(cmd, "power-status") == 0) {
        ui::powerStatus();
        printBootTimes();
    } else if (strcmp(cmd, "power-test") == 0 && arg) {
        unsigned secs = 0;
        if (!strcmp(arg, "off")) ui::powerTest(false);
        else if (!strcmp(arg, "sleep")) ui::powerTestSleep(2);
        else if (sscanf(arg, "sleep %u", &secs) == 1 && secs >= 1 && secs <= 60) ui::powerTestSleep(secs);
        else if (!strcmp(arg, "idle-sleep")) ui::powerTestIdleSleep();
        else if (sscanf(arg, "keep %x", &secs) == 1) ui::powerTestKeep(secs);
        else Serial.println("[POWER] usage: :power-test off|sleep [1-60]|idle-sleep|keep <hex>");
    } else if (strcmp(cmd, "led") == 0) {
        auto r = hal::ledsRead();
        const char *names[] = {"app", "system", "feedback", "alert"};
        Serial.printf("[LED] top=%s fx=%s out=", r.top < 0 ? "none" : names[r.top], desk::fxName(r.fx));
        for (int i=0; i<8; ++i) Serial.printf("%s%02X%02X%02X", i ? " " : "", r.out[i].r, r.out[i].g, r.out[i].b);
        Serial.printf("\n[LED] show_us last=%u max=%u count=%u\n", r.last_us, r.max_us, r.count);
    } else if (strcmp(cmd, "ledfx") == 0 && arg) {
        desk::FxSpec s{desk::Fx::Off, desk::kLedSelect, desk::kLvlFocus, 0, 0, 1000, 1, millis()};
        int n = 0; char extra = 0;
        bool valid = true;
        if (!strcmp(arg, "off")) hal::ledDebugStop();
        else {
            if (sscanf(arg, "marker %d %c", &n, &extra)==1 && n>=0 && n<8) {
                s.fx=desk::Fx::Marker; s.slot=n;
            } else if (sscanf(arg, "progress %d %c", &n, &extra)==1 && n>=0 && n<=100) {
                s.fx=desk::Fx::Progress; s.frac_q15=(uint32_t)n*32768/100;
            } else if (!strcmp(arg, "busy")) s.fx=desk::Fx::Busy;
            else if (!strcmp(arg, "breathe")) { s.fx=desk::Fx::Breathe; s.period_ms=2000; }
            else if (!strcmp(arg, "alert")) { s.fx=desk::Fx::Alert; s.color=desk::kLedAlert; s.level=desk::kLvlMax; }
            else if (!strcmp(arg, "flash ok") || !strcmp(arg, "flash bad")) {
                s.fx=desk::Fx::Flash; s.level=desk::kLvlMax;
                s.color=!strcmp(arg, "flash ok") ? desk::kLedOk : desk::kLedBad;
            } else valid=false;
            if (valid) hal::ledDebug(s);
        }
        Serial.printf("[LED] debug fx=%s\n", valid ? desk::fxName(s.fx) : "invalid");
    } else if (strcmp(cmd, "coop") == 0 && arg) {
        coopCommand(arg);
    } else if (strcmp(cmd, "crx") == 0 && arg) {
        // ":crx <src mac 12 hex> <packet hex>": a received co-op packet from the USB test link.
        char *hx = strchr(arg, ' ');
        if (hx) *hx++ = 0;
        uint8_t mac[6], pkt[250];
        const size_t n = hx ? strlen(hx) / 2 : 0;
        if (strlen(arg) == 12 && desk::fromHex(arg, mac, 6) && hx && n <= sizeof(pkt) && desk::fromHex(hx, pkt, n))
            sys::coopInject(mac, pkt, n);
        else if (hx && n > sizeof(pkt) && strlen(arg) == 12 && desk::fromHex(arg, mac, 6))
            sys::coopInject(mac, pkt, sizeof(pkt) + 1);  // counted as too long, never copied
        else
            Serial.println("[COOP] :crx rejected (expects <mac12> <hex>)");
    } else if (strcmp(cmd, "smoke-exit-app") == 0) {
        if (app::active() && !sys::timerAlert()) ui::home();
    } else if (strcmp(cmd, "smoke") == 0) {
        smoke();
    } else if (strcmp(cmd, "launch") == 0 && arg) {
        ui::home();
        ui::launchApp(arg);
    } else if (strcmp(cmd, "stop") == 0) {
        app::stop("serial :stop");
        ui::home();
    } else if (strcmp(cmd, "home") == 0) {
        ui::home();
    } else if (strcmp(cmd, "uninstall") == 0 && arg) {
        char *keep = strchr(arg, ' ');
        if (keep) *keep++ = 0;
        char err[96];
        if (!sys::uninstallApp(arg, keep && strcmp(keep, "keep") == 0, err, sizeof(err)))
            Serial.printf("[STORE] uninstall failed: %s\n", err);
    } else if (strcmp(cmd, "addtoken") == 0 && arg) {
        Serial.printf("[AUTH] token hash %s\n", sys::authAddHash(arg) ? "added" : "rejected");
    } else if (strcmp(cmd, "wifi") == 0 && arg) {
        // USB provisioning (physical access): ":wifi <hex ssid> <hex password>".
        // Hex keeps spaces and symbols intact; the password is never printed.
        char *hp = strchr(arg, ' ');
        if (hp) *hp++ = 0;
        char ssid[33] = {}, pass[65] = {};
        const size_t ls = strlen(arg) / 2, lp = hp ? strlen(hp) / 2 : 0;
        const bool ok = ls >= 1 && ls <= 32 && lp <= 63 && desk::fromHex(arg, (uint8_t *)ssid, ls) &&
                        (lp == 0 || desk::fromHex(hp, (uint8_t *)pass, lp));
        if (hp) memset(hp, 0, strlen(hp));
        if (!ok) {
            Serial.println("[NET] :wifi rejected (expects hex ssid, hex password)");
        } else {
            Serial.printf("[NET] credentials for '%s' received over USB\n", ssid);
            sys::netRequestConnect(ssid, pass);
        }
        memset(pass, 0, sizeof(pass));
    } else if (strcmp(cmd, "panic") == 0) {
        Serial.printf("[TEST] forced abort() while app '%s' is in the foreground\n", app::activeId());
        Serial.flush();
        abort();
    } else if (strcmp(cmd, "hang") == 0) {
        Serial.println("[TEST] spinning the loop task without yielding (task watchdog test)");
        Serial.flush();
        for (;;) {
        }
    } else if (strcmp(cmd, "mathbench") == 0) {
        Serial.printf("[MATH] cpu_mhz=%u\n", (unsigned)getCpuFrequencyMhz());
        const float inputs[] = {0.1f, 10.0f, 100.0f, 1000.0f, 10000.0f};
        for (float base : inputs) {
            volatile float result = 0;
            const uint32_t start = micros();
            for (int i = 0; i < 256; ++i) {
                const float x = base + (float)i * 0.01f;
                result = result + sinf(x) + cosf(x);
            }
            Serial.printf("[MATH] base=%.1f sincos256_us=%u result=%.3f\n", (double)base,
                          (unsigned)(micros() - start), (double)result);
            result = 0;
            const uint32_t fast_start = micros();
            for (int i = 0; i < 256; ++i) {
                const float x = base + (float)i * 0.01f;
                result = result + desk_sinf(x) + desk_cosf(x);
            }
            Serial.printf("[MATH] fast_base=%.1f sincos256_us=%u result=%.3f\n", (double)base,
                          (unsigned)(micros() - fast_start), (double)result);
        }
        Serial.println("[MATH] END");
    } else if (strcmp(cmd, "net") == 0) {
        const sys::NetStatus n = sys::netStatus();
        Serial.printf("[NET] state %s ip %s ssid '%s' ap %s err '%s'\n", sys::netStateName(n.state), n.ip, n.ssid,
                      n.ap_on ? n.ap_ssid : "off", n.last_error);
    } else if (strcmp(cmd, "fs") == 0) {
        Serial.printf("[FS] total=%llu used=%llu free=%llu\n", (unsigned long long)sys::fsTotal(),
                      (unsigned long long)sys::fsUsed(), (unsigned long long)sys::fsFree());
    } else {
        Serial.printf("[help] unknown command ':%s'\n", cmd);
    }
}

void console() {
    while (Serial.available()) {
        const int c = Serial.read();
        if (s_in_line) {
            if (c == '\n' || c == '\r') {
                s_line[s_line_len] = 0;
                s_in_line = false;
                lineCommand(s_line);
            } else if (s_line_len < sizeof(s_line) - 1) {
                s_line[s_line_len++] = (char)c;
            }
            continue;
        }
        switch (c) {
            case ':': s_in_line = true, s_line_len = 0; break;
            case 'a': ui::injectKey('a', 'c'); break;
            case 'b': ui::injectKey('b', 'c'); break;
            case 'A': ui::injectKey('a', 'l'); break;
            case 'B': ui::injectKey('b', 'l'); break;
            case 'd': ui::injectKey('a', 'd'); break;
            case 'u': ui::injectKey('a', 'u'); break;
            case 'D': ui::injectKey('b', 'd'); break;
            case 'U': ui::injectKey('b', 'u'); break;
            case 's':  // the host asked for it and is reading: block instead of dropping
                Serial.setTxTimeoutMs(250);
                hal::screenshot(Serial);
                Serial.flush();
                Serial.setTxTimeoutMs(0);
                break;
            case 'm': printMem("now"); break;
            case 'l': listApps(); break;
            case 'p': app::perfLog(millis(), true); break;
            case 'h': case '?': help(); break;
            default: break;
        }
    }
}

void handleBus() {
    sys::Message m;
    while (sys::busPop(&m)) {
        switch (m.cmd) {
            case sys::Cmd::AppsChanged:
                // Repository reads can wait on the filesystem lock held by an
                // installer. Refresh the launcher cache when no app is drawing.
                s_reload_apps = true;
                ui::dirty();
                break;
            case sys::Cmd::Launch:
                ui::home();
                ui::wake();
                ui::launchApp(m.arg);
                break;
            case sys::Cmd::Key: ui::injectKey(m.arg[0], m.arg[1] == 'L' ? 'l' : m.arg[1]); break;
            case sys::Cmd::Toast: ui::toast(m.arg); break;
            case sys::Cmd::ShowPairCode: ui::showPairCode(); break;
            case sys::Cmd::NetChanged: ui::dirty(); break;
            case sys::Cmd::SettingsChanged: ui::wake(); ui::applySettings(); sys::timerSettingsChanged(); break;
            case sys::Cmd::TimerCmd: ui::wake(); sys::timerCommand(m.arg); break;
            case sys::Cmd::FactoryReset:
                if (!sys::nvsPutU32("reset_pending", 1)) { ui::toast("Reset save failed"); break; }
                app::stop("factory reset");
                delay(200);
                ESP.restart();
                break;
            case sys::Cmd::Reboot:
                Serial.println("[SYS] restart requested from the phone");
                app::stop("restart");
                delay(200);
                ESP.restart();
                break;
            default: break;
        }
    }
    char id[41];
    if (sys::busPendingStop(id)) {
        if (app::active() && strcmp(app::activeId(), id) == 0) {
            app::stop("app is being updated or removed");
            ui::home();
            ui::toast("App updated");
        }
        sys::busStopDone();
    }
    if (s_reload_apps && !app::active()) {
        ui::appsReload();
        s_reload_apps = false;
    }
}

void publishStatus(uint32_t now) {
    sys::DeviceStatus s = {};
    s.uptime_s = now / 1000;
    s.free_heap = heap_caps_get_free_size(MALLOC_CAP_DEFAULT);
    s.max_alloc = heap_caps_get_largest_free_block(MALLOC_CAP_DEFAULT);
    s.min_free = heap_caps_get_minimum_free_size(MALLOC_CAP_DEFAULT);
    if (app::active() || app::runtime().state() == rt::State::Failed) {
        rt::Runtime &r = app::runtime();
        snprintf(s.app_id, sizeof(s.app_id), "%s", app::activeId());
        const rt::State st = r.state();
        snprintf(s.app_state, sizeof(s.app_state), "%s",
                 st == rt::State::Running ? "running" : st == rt::State::Paused ? "paused" : st == rt::State::Failed ? "failed" : "idle");
        const app::Perf &p = app::perf();
        s.app_fps10 = p.fps10;
        s.app_update_us = p.upd_avg;
        s.app_draw_us = p.drw_avg;
        s.app_flush_us = p.fl_avg;
        s.app_mem = r.stats().mem_used;
        s.app_mem_limit = r.stats().mem_limit;
    }
    ui::Screen *top = ui::top();
    snprintf(s.screen, sizeof(s.screen), "%s", top ? top->name() : "");
    s.brightness = hal::backlightPercent();
    s.dimmed = ui::dimmed();
    sys::timerStatus(s.timer_json, sizeof(s.timer_json));
    sys::statusPut(s);
}

void safeModeHold() {
    // Holding PLUS (not BOOT: it is a strapping pin) for 3 s at power-up.
    if (!hal::buttonsHeldAtBoot(hal::KEY_A)) return;
    Arduino_GFX *g = hal::gfx();
    const uint32_t t0 = millis();
    while (hal::buttonRawHeld(hal::KEY_A) && millis() - t0 < 3000) {
        g->fillScreen(ui::col::BG);
        ui::textCenter(g, "SAFE MODE?", 40, ui::col::ACCENT, 2);
        ui::textCenter(g, "keep holding PLUS", 66, ui::col::MUTED);
        g->fillRect(14, 84, (int)(100 * (millis() - t0) / 3000), 6, ui::col::ACCENT);
        hal::flush();
        delay(50);
    }
}
}  // namespace

void setup() {
    // Input remains priority 3. The foreground completes frames at priority 2;
    // loop() reserves 2-5 ms for HTTP/background work every iteration (a quarter
    // of the frame time after frames longer than 40 ms).
    vTaskPrioritySet(nullptr, 2);
    // Milliseconds since the chip reset (RTC timer): includes ROM, bootloader and
    // app start-up, which millis() misses. The PWR key's own delay is hardware.
    auto since_reset_ms = [] { return (unsigned)(esp_rtc_get_time_us() / 1000); };
    const unsigned r_setup = since_reset_ms(), app_ms = (unsigned)(esp_timer_get_time() / 1000);
    // Logging must never stall the device when no host reads the USB port:
    // a 4 KB buffer absorbs bursts, and a zero timeout drops what does not fit.
    Serial.setTxBufferSize(4096);
    Serial.begin(115200);
    Serial.setTxTimeoutMs(0);
    const uint32_t t0 = millis();
    sys::settingsBegin();
    hal::ledsBegin();
    hal::ledsMax(sys::settingsGet().led_max);
    hal::ledFx(hal::LED_FEEDBACK, {desk::Fx::Progress, desk::kLedSelect, desk::kLvlDim, 0, 32768, 0, 0, 0});
    hal::ledsShow(millis());
    const unsigned r_led = since_reset_ms();
    hal::displayBegin();
    Arduino_GFX *g = hal::gfx();
    g->fillScreen(ui::col::BG);
    ui::textCenter(g, "C6 DESK", 50, ui::col::ACCENT, 2);
    ui::textCenter(g, sys::kFirmwareVersion, 72, ui::col::MUTED);
    ui::textCenter(g, "STARTING...", 96, ui::col::TEXT);
    hal::flush();
    hal::backlight(sys::settingsGet().brightness);  // the saved brightness from the first frame
    const unsigned r_lcd = since_reset_ms();

    hal::buttonsBegin();
    safeModeHold();
    const bool force_safe = hal::buttonsHeldAtBoot(hal::KEY_A) && hal::buttonRawHeld(hal::KEY_A);
    sys::bootGuardBegin(force_safe);
    sys::otaBootReport();
    const sys::BootInfo &bi = sys::bootInfo();
    Serial.printf("\n[BOOT] C6 Desk %s, reset: %s%s%s, streak %u%s\n", sys::kFirmwareVersion, bi.reason_name,
                  bi.crashed_app[0] ? ", foreground app was " : "", bi.crashed_app, bi.abnormal_streak,
                  bi.safe_mode ? ", SAFE MODE" : "");
    const esp_partition_t *run = esp_ota_get_running_partition();
    Serial.printf("[BOOT] running from %s @0x%06x\n", run ? run->label : "?", run ? (unsigned)run->address : 0);
    printMem("boot");

    if (sys::nvsGetU32("reset_pending", 0)) {
        // No network handlers or app file handles exist at this boot stage.
        const bool erased = sys::fsFormat();
        const bool cleared = erased && sys::settingsFactoryReset();
        sys::timerInvalidateRetention();
        s_reset_failed = !cleared;
        Serial.printf("[SYS] factory reset %s\n", cleared ? "complete" : "failed; pending intent retained");
    }
    char log[160];
    if (!sys::fsBegin(log, sizeof(log))) Serial.printf("[BOOT] %s\n", log);
    else if (log[0]) Serial.printf("[STORE] recovery: %s\n", log);
    Serial.printf("[FS] total=%llu used=%llu\n", (unsigned long long)sys::fsTotal(), (unsigned long long)sys::fsUsed());

    sys::busBegin();
    sys::appsvcBegin(xTaskGetCurrentTaskHandle());
    sys::authBegin();
    sys::clockBegin();
    ui::begin();
    if (!bi.safe_mode && !s_reset_failed) sys::installBuiltinsOnFirstBoot();
    ui::appsReload();

    sys::netBegin(bi.safe_mode || s_reset_failed);
    if (!bi.safe_mode && !s_reset_failed) sys::webBegin();
    if (!bi.safe_mode && !s_reset_failed) sys::catalogBegin();

    ui::push(s_reset_failed ? ui::makeResetRecovery() : ui::makeLauncher());
    if (!s_reset_failed) sys::timerBegin();
    if (bi.safe_mode) {
        ui::push(ui::makeNotice("SAFE MODE", "Wi-Fi and the phone page are off. Apps are not started automatically. "
                                             "Restart to leave safe mode."));
    } else if (sys::netStatus().state == sys::NetState::ApOnly) {
        ui::push(ui::makeWifiInfo());  // first run: show how to connect a phone
    }
    if (!bi.safe_mode && bi.crashed_app[0]) {
        char body[200];
        snprintf(body, sizeof(body), "The device restarted (%s) while '%s' was open. It was not reopened.",
                 bi.reason_name, bi.crashed_app);
        ui::push(ui::makeNotice("RECOVERED", body));
    }
    hal::ledBootDone(millis());
    printMem("ready");
    Serial.printf("[BOOT] ready in %lu ms\n", (unsigned long)(millis() - t0));
    s_boot = {(int)esp_reset_reason(), r_setup, r_led, r_lcd, since_reset_ms()};
    Serial.printf("[BOOT] app start-up %u ms before setup\n", app_ms);
    printBootTimes();
    help();
}

void loop() {
    const uint32_t now = millis();
    console();
    handleBus();
    sys::netLoop(now);
    if (!s_reset_failed) sys::timerLoop();
    ui::loop(now);
    // After ui::loop: key edges already queued reach the co-op session before it
    // closes catch windows or confirms ticks in this pass (review 44 F3).
    if (sys::coopLoop(millis())) ui::dirty();
    hal::ledsShow(millis());
    app::perfLog(now);
    static const ui::Screen *s_last_top = nullptr;
    if (now - s_last_status >= 1000 || ui::top() != s_last_top) {  // immediately on screen changes
        s_last_status = now;
        s_last_top = ui::top();
        publishStatus(now);
    }
    if (now - s_last_mem >= 60000) {
        s_last_mem = now;
        printMem("periodic");
    }
    if (!s_healthy && now > 30000) {
        s_healthy = true;
        sys::bootGuardHealthy();
    }
    if (s_healthy && now > 60000 && !sys::bootInfo().safe_mode && !s_reset_failed)
        sys::otaConfirmIfPending();
    // The HTTP server runs at priority 1, below this task (DA4), so it only gets
    // the CPU while loop() sleeps here. A legal but slow app (e.g. 150 ms per
    // frame) left it ~5 ms per frame and /api/status took 2-30 s (R-H-HTTP).
    // After a long frame (update+draw > 40 ms) yield a quarter of the frame time
    // instead; normal game frames (< 15 ms) keep the 2-5 ms yield.
    uint32_t background_ms = sys::installBusy() ? 2 : 5;
    {
        const rt::Runtime &r = app::runtime();
        if (r.state() == rt::State::Running) {
            const uint32_t frame_ms = (r.stats().update_us_last + r.stats().draw_us_last) / 1000;
            if (frame_ms > 40 && frame_ms / 4 > background_ms) background_ms = frame_ms / 4;
        }
    }
    const TickType_t ticks = pdMS_TO_TICKS(background_ms);
    vTaskDelay(ticks ? ticks : 1);
}
