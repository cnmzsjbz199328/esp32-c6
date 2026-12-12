#include "screens.h"

#include <Arduino.h>
#include <WiFi.h>
#include <esp_heap_caps.h>
#include <esp_timer.h>
#include <math.h>
#include <string.h>
#include <time.h>

#include "../app/host.h"
#include "../core/repo.h"
#include "../hal/display.h"
#include "../sys/auth.h"
#include "../sys/clock.h"
#include "../sys/net.h"
#include "../sys/settings.h"
#include "../sys/storage.h"
#include "../sys/timer.h"
#include "../sys/web.h"

namespace ui {

// ---------------------------------------------------------------- app cache

namespace {
AppEntry s_apps[desk::kAppsMax];
int s_napps = 0;
uint32_t s_gen = 0;
}  // namespace

void appsReload() {
    char ids[desk::kAppsMax][41];
    const int n = desk::repoList(sys::kFsRoot, ids, desk::kAppsMax);
    desk::Manifest *m = new desk::Manifest();
    s_napps = 0;
    for (int i = 0; m && i < n; ++i) {
        if (!desk::repoLoad(sys::kFsRoot, ids[i], m, nullptr)) continue;
        AppEntry &e = s_apps[s_napps++];
        snprintf(e.id, sizeof(e.id), "%s", m->id);
        snprintf(e.name, sizeof(e.name), "%s", m->name);
        snprintf(e.version, sizeof(e.version), "%s", m->version);
        snprintf(e.category, sizeof(e.category), "%s", m->category);
        e.color = m->color;
        e.led = (m->caps & desk::kCapLed) != 0;
        e.crashes = sys::appCrashCount(m->id);
    }
    delete m;
    ++s_gen;
    Serial.printf("[UI] %d apps installed\n", s_napps);
}

uint32_t appsGeneration() { return s_gen; }

int appsCount() { return s_napps; }
const AppEntry *appAt(int i) { return (i >= 0 && i < s_napps) ? &s_apps[i] : nullptr; }
const AppEntry *appFind(const char *id) {
    for (int i = 0; i < s_napps; ++i)
        if (strcmp(s_apps[i].id, id) == 0) return &s_apps[i];
    return nullptr;
}

// ---------------------------------------------------------------- icons

void drawIcon(Arduino_GFX *g, Icon ic, int cx, int cy, int s, uint16_t fg, char letter) {
    const int r = s / 2;
    switch (ic) {
        case Icon::Clock:
            g->drawCircle(cx, cy, r, fg);
            g->drawCircle(cx, cy, r - 1, fg);
            g->drawLine(cx, cy, cx, cy - r + 4, fg);
            g->drawLine(cx, cy, cx + r / 2, cy + 1, fg);
            g->fillCircle(cx, cy, 2, fg);
            break;
        case Icon::Timer:
            g->drawCircle(cx, cy + 2, r - 2, fg);
            g->drawCircle(cx, cy + 2, r - 3, fg);
            g->fillRect(cx - 3, cy - r - 1, 7, 3, fg);
            g->drawLine(cx, cy + 2, cx + r / 3, cy - r / 3, fg);
            g->fillCircle(cx, cy + 2, 2, fg);
            break;
        case Icon::Games:
            g->fillRoundRect(cx - r, cy - r / 2, s, r + 2, r / 2, fg);
            g->fillRect(cx - r / 2 - 4, cy - 1, 9, 3, 0);
            g->fillRect(cx - r / 2 - 1, cy - 4, 3, 9, 0);
            g->fillCircle(cx + r / 2, cy - 2, 2, 0);
            g->fillCircle(cx + r / 2 + 4, cy + 2, 2, 0);
            break;
        case Icon::Apps: {
            const int q = r - 2;
            for (int i = 0; i < 4; ++i)
                g->fillRoundRect(cx - q - 1 + (i % 2) * (q + 2), cy - q - 1 + (i / 2) * (q + 2), q, q, 3, fg);
            break;
        }
        case Icon::Store:
            g->drawRoundRect(cx - r + 2, cy - r / 2, s - 4, r + r / 2 + 1, 3, fg);
            g->drawCircle(cx, cy - r / 2, r / 2, fg);
            g->fillRect(cx - r / 2 - 1, cy - r / 2 + 1, r + 3, r / 2, 0);  // keep only the handle top
            g->drawCircle(cx, cy - r / 2, r / 2, fg);
            g->fillRect(cx - r + 3, cy - r / 2 + 1, s - 6, r + r / 2 - 1, 0);
            g->drawRoundRect(cx - r + 2, cy - r / 2, s - 4, r + r / 2 + 1, 3, fg);
            g->fillTriangle(cx - 5, cy + 1, cx + 5, cy + 1, cx, cy + 7, fg);
            g->fillRect(cx - 1, cy - 5, 3, 7, fg);
            break;
        case Icon::Settings: {
            static const int8_t kDir[8][2] = {{0, -10}, {7, -7}, {10, 0}, {7, 7}, {0, 10}, {-7, 7}, {-10, 0}, {-7, -7}};
            for (auto &d : kDir) g->fillCircle(cx + d[0] * r / 12, cy + d[1] * r / 12, max(2, r / 5), fg);
            g->fillCircle(cx, cy, r * 2 / 3, fg);
            g->fillCircle(cx, cy, r / 4 + 1, 0);
            break;
        }
        case Icon::Letter: {
            char t[2] = {letter ? letter : '?', 0};
            const int sz = s >= 40 ? 4 : (s >= 24 ? 2 : 1);
            text(g, t, cx - 3 * sz + 1, cy - 4 * sz + 1, fg, sz);
            break;
        }
    }
}

namespace {

// ---------------------------------------------------------------- launcher
//
// Ring launcher in the disc style of the SelfTest overview (f8a3e99): every
// entry is on screen at once, one 60-degree ring segment and icon each,
// clockwise from 12 o'clock in B-next order. The focused entry gets the wide
// segment, a white icon and a gold focus circle; its name and one live line
// sit in the centre. Corners: time, Wi-Fi, active timer, date.

struct LaunchItem {
    const char *name;
    Icon icon;
    uint16_t color;
};
const LaunchItem kItems[] = {
    {"CLOCK", Icon::Clock, 0x3B5A}, {"TIMER", Icon::Timer, 0xD2A6}, {"GAMES", Icon::Games, 0xC28A},
    {"APPS", Icon::Apps, 0x3BDA},   {"STORE", Icon::Store, 0x2D2C}, {"SETTINGS", Icon::Settings, 0x632C},
};
constexpr int kNItems = sizeof(kItems) / sizeof(kItems[0]);
static_assert(kNItems == 6, "ring geometry and kLedForItem assume six entries");

// Ring numbers from SelfTest/ui_theme.h, in half pixels around (64.0, 64.0).
constexpr int32_t kRingOuterX2 = 125;  // 62.5 px
constexpr int32_t kRingInnerX2 = 117;  // 58.5 px: inner edge of a 4 px segment
constexpr int32_t kRingFocusX2 = 113;  // 56.5 px: inner edge of the 6 px focused segment
constexpr int kSlotDeg = 360 / kNItems;
constexpr int kSegHalfDeg = 26;  // 52 deg of arc + 8 deg gap per slot
constexpr int kIconRadius = 42, kIconSize = 20, kFocusCircleR = 13;
constexpr int kNameY = 55, kInfoY = 67;  // size-1 text in the free band between the side icons
// The LED ring has 45-degree slots: light the one nearest each entry's angle.
constexpr uint8_t kLedForItem[kNItems] = {0, 1, 3, 4, 5, 7};

class Launcher : public Screen {
public:
    Launcher() {
        for (int k = 0; k < kNItems; ++k) {
            const float a = (float)(k * kSlotDeg) * (float)M_PI / 180.0f;
            const float a0 = (float)(k * kSlotDeg - kSegHalfDeg) * (float)M_PI / 180.0f;
            const float a1 = (float)(k * kSlotDeg + kSegHalfDeg) * (float)M_PI / 180.0f;
            icon_x_[k] = (int16_t)lroundf(64 + kIconRadius * sinf(a));
            icon_y_[k] = (int16_t)lroundf(64 - kIconRadius * cosf(a));
            // Segment edges as screen direction vectors (x right, y down) x 1024.
            seg_[k][0] = (int16_t)lroundf(1024 * sinf(a0));
            seg_[k][1] = (int16_t)lroundf(-1024 * cosf(a0));
            seg_[k][2] = (int16_t)lroundf(1024 * sinf(a1));
            seg_[k][3] = (int16_t)lroundf(-1024 * cosf(a1));
        }
    }
    const char *name() const override { return "launcher"; }
    uint32_t refreshMs() const override { return 1000; }
    int ledSlot() const override { return kLedForItem[sel_]; }
    void enter() override { store_pct_ = -1; }  // storage may have changed in a sub-screen
    void event(const Event &e) override {
        if (e.key == Key::B && e.ev == Ev::Click) sel_ = (sel_ + 1) % kNItems;
        else if (e.key == Key::A && e.ev == Ev::Long) sel_ = (sel_ + kNItems - 1) % kNItems;
        else if (e.key == Key::A && e.ev == Ev::Click) open();
        Serial.printf("[UI] launcher -> %s\n", kItems[sel_].name);
    }
    void render(Arduino_GFX *g, uint32_t) override {
        g->fillScreen(col::BG);
        drawRing(g);
        for (int k = 0; k < kNItems; ++k)
            drawIcon(g, kItems[k].icon, icon_x_[k], icon_y_[k], kIconSize, k == sel_ ? col::TEXT : kItems[k].color);
        g->drawCircle(icon_x_[sel_], icon_y_[sel_], kFocusCircleR, col::ACCENT);
        textCenter(g, kItems[sel_].name, kNameY, col::TEXT);
        char line[16];
        uint16_t c = col::MUTED;
        infoLine(line, sizeof(line), &c);
        textCenter(g, line, kInfoY, c);
        drawCorners(g);
    }

private:
    static uint16_t dim(uint16_t c) { return (c >> 1) & 0x7BEF; }

    // Same pixel rule as SelfTest's ring, but tested per frame with integer
    // cross products instead of a 9 KB angle table: the launcher redraws at
    // most once a second plus on key presses, and heap belongs to the apps.
    void drawRing(Arduino_GFX *g) const {
        const int32_t outer2 = kRingOuterX2 * kRingOuterX2, inner2 = kRingInnerX2 * kRingInnerX2,
                      focus2 = kRingFocusX2 * kRingFocusX2;
        for (int y = 0; y < 128; ++y) {
            const int32_t dy = 2 * y + 1 - 128;
            for (int x = 0; x < 128; ++x) {
                const int32_t dx = 2 * x + 1 - 128, d2 = dx * dx + dy * dy;
                if (d2 > outer2 || d2 < focus2) continue;
                for (int k = 0; k < kNItems; ++k) {
                    // Inside segment k: clockwise of its start edge, anticlockwise of its end edge.
                    if (seg_[k][0] * dy - seg_[k][1] * dx < 0 || dx * seg_[k][3] - dy * seg_[k][2] < 0) continue;
                    if (k == sel_) g->drawPixel(x, y, kItems[k].color);
                    else if (d2 >= inner2) g->drawPixel(x, y, dim(kItems[k].color));
                    break;
                }
            }
        }
    }

    // One live line under the focused name (fits up to ~17 characters).
    void infoLine(char *out, size_t cap, uint16_t *c) {
        out[0] = 0;
        switch (sel_) {
            case 0: {
                struct tm t;
                if (sys::clockLocal(&t)) strftime(out, cap, "%A", &t);
                else snprintf(out, cap, "no time"), *c = col::BAD;
                break;
            }
            case 1: {
                using S = desk::Timer::State;
                static const char *const kState[] = {"ready", "running", "paused", "time up"};
                const S s = sys::timerModel().state();
                snprintf(out, cap, "%s", kState[(unsigned)s]);
                if (s == S::Running) *c = col::ACCENT;
                else if (s == S::Alarm) *c = col::BAD;
                break;
            }
            case 2:
            case 3: {
                const bool games = sel_ == 2;
                int n = 0;
                for (int i = 0; i < appsCount(); ++i)
                    if (strcmp(appAt(i)->category, games ? "game" : "tool") == 0) ++n;
                if (!n) snprintf(out, cap, "no %s", games ? "games" : "apps");
                else snprintf(out, cap, "%d %s%s", n, games ? "game" : "app", n == 1 ? "" : "s");
                break;
            }
            case 4: {
                // A full filesystem walk: once per arrival on STORE, not once a second.
                if (store_pct_ < 0 || store_gen_ != appsGeneration()) {
                    const uint64_t total = sys::fsTotal();
                    store_pct_ = total ? (int)(sys::fsUsed() * 100 / total) : 0;
                    store_gen_ = appsGeneration();
                }
                snprintf(out, cap, "%d%% used", store_pct_);
                if (store_pct_ > 90) *c = col::BAD;
                break;
            }
            case 5: {
                const sys::NetStatus n = sys::netStatus();
                snprintf(out, cap, "%s",
                         n.state == sys::NetState::Connected    ? "online"
                         : n.ap_on                              ? "setup AP"
                         : n.state == sys::NetState::Connecting ? "joining"
                         : n.state == sys::NetState::Failed     ? "no wifi"
                                                                : "wifi off");
                break;
            }
        }
    }

    // Corner text is at most 6 characters and flush with the screen edge, so it
    // stays outside the ring's outer radius.
    static int rightX(const char *s) { return 129 - 6 * (int)strlen(s); }  // last lit column = 127
    void drawCorners(Arduino_GFX *g) const {
        struct tm t;
        const bool have_time = sys::clockLocal(&t);
        char s[12];
        // top left: time (24 h, as the old header)
        if (have_time) snprintf(s, sizeof(s), "%02d:%02d", t.tm_hour, t.tm_min);
        else snprintf(s, sizeof(s), "--:--");
        text(g, s, 1, 1, have_time ? col::MUTED : col::LINE);
        // top right: Wi-Fi (signal bars when connected)
        const sys::NetStatus n = sys::netStatus();
        if (n.state == sys::NetState::Connected) {
            const int bars = n.rssi >= -55 ? 4 : n.rssi >= -65 ? 3 : n.rssi >= -75 ? 2 : 1;
            for (int i = 0; i < 4; ++i) g->fillRect(117 + i * 3, 6 - 2 * i, 2, 2 + 2 * i, i < bars ? col::OK : col::LINE);
        } else {
            const char *w = n.ap_on ? "AP" : n.state == sys::NetState::Connecting ? "..." : "OFF";
            text(g, w, rightX(w), 1, n.ap_on ? col::ACCENT : n.state == sys::NetState::Connecting ? col::MUTED : col::BAD);
        }
        // bottom left: timer, only while it is not idle
        const desk::Timer &tm = sys::timerModel();
        if (tm.state() != desk::Timer::State::Idle) {
            const uint32_t sec = (uint32_t)((tm.remaining(esp_timer_get_time()) + 999999) / 1000000);
            if (sec < 6000) snprintf(s, sizeof(s), "%02u:%02u", (unsigned)(sec / 60), (unsigned)(sec % 60));
            else snprintf(s, sizeof(s), "%uh%02u", (unsigned)(sec / 3600), (unsigned)(sec / 60 % 60));
            const uint16_t c = tm.state() == desk::Timer::State::Running ? col::ACCENT
                               : tm.state() == desk::Timer::State::Alarm ? col::BAD
                                                                          : col::MUTED;
            text(g, s, 1, 120, c);
        }
        // bottom right: date
        if (have_time) {
            strftime(s, sizeof(s), "%d %b", &t);
            text(g, s, rightX(s), 120, col::MUTED);
        }
    }
    void open() {
        switch (sel_) {
            case 0: push(makeClock()); break;
            case 1: push(makeTimer()); break;
            case 2: push(makeAppList("game", "GAMES")); break;
            case 3: push(makeAppList("tool", "APPS")); break;
            case 4: push(makeStore()); break;
            case 5: push(makeSettings()); break;
        }
    }
    int sel_ = 0;
    int16_t icon_x_[kNItems], icon_y_[kNItems];
    int16_t seg_[kNItems][4];  // start (x, y), end (x, y)
    int store_pct_ = -1;
    uint32_t store_gen_ = 0;
};

// ---------------------------------------------------------------- app list

class AppList : public Screen {
public:
    AppList(const char *cat, const char *title) {
        snprintf(cat_, sizeof(cat_), "%s", cat);
        snprintf(title_, sizeof(title_), "%s", title);
    }
    const char *name() const override { return "applist"; }
    void enter() override { rebuild(); }
    void tick(uint32_t) override {
        if (gen_ != appsGeneration()) rebuild(), dirty();
    }
    int ledSlot() const override { return rows() ? sel_ % 8 : -1; }
    void event(const Event &e) override {
        if (e.key == Key::B && e.ev == Ev::Long) return pop();
        const int n = rows();
        if (!n) return;
        if (e.key == Key::B && e.ev == Ev::Click) sel_ = (sel_ + 1) % n;
        else if (e.key == Key::A && e.ev == Ev::Long) sel_ = (sel_ + n - 1) % n;
        else if (e.key == Key::A && e.ev == Ev::Click) {
            if (sel_ == n_) push(makeCoop());  // the native co-op entry, after the installed games
            else launchApp(appAt(idx_[sel_])->id);
        }
    }
    void render(Arduino_GFX *g, uint32_t) override {
        g->fillScreen(col::BG);
        drawHeader(g, title_);
        const int n = rows();
        if (!n) {
            textWrap(g, "No apps here yet. Install from the phone page or the STORE.", 6, 34, 19, 6, col::MUTED);
            drawFooter(g, "B HOLD: BACK");
            return;
        }
        int first = sel_ - 2;
        if (first > n - 4) first = n - 4;
        if (first < 0) first = 0;
        for (int i = 0; i < 4 && first + i < n; ++i) {
            const int y = 17 + i * 25;
            const bool on = first + i == sel_;
            if (first + i == n_) {  // CO-OP: built into the firmware, not an installed app
                g->fillRoundRect(2, y, 124, 23, 4, on ? col::LINE : col::BG);
                if (on) g->drawRoundRect(2, y, 124, 23, 4, col::ACCENT);
                g->fillRoundRect(5, y + 3, 17, 17, 4, col::ACCENT);
                text(g, "2", 11, y + 8, col::BG);
                text(g, "CO-OP", 26, y + 4, on ? col::TEXT : col::MUTED);
                text(g, "2 players, radio", 26, y + 13, col::MUTED);
                continue;
            }
            const AppEntry *a = appAt(idx_[first + i]);
            g->fillRoundRect(2, y, 124, 23, 4, on ? col::LINE : col::BG);
            if (on) g->drawRoundRect(2, y, 124, 23, 4, col::ACCENT);
            g->fillRoundRect(5, y + 3, 17, 17, 4, a->color);
            char l[2] = {(char)toupper(a->name[0]), 0};
            text(g, l, 11, y + 8, col::TEXT);
            text(g, a->name, 26, y + 4, on ? col::TEXT : col::MUTED);
            char sub[24];
            snprintf(sub, sizeof(sub), "v%s%s", a->version, a->crashes ? " !" : "");
            text(g, sub, 26, y + 13, a->crashes ? col::BAD : col::MUTED);
        }
        drawFooter(g, "A OPEN   B NEXT");
    }

private:
    void rebuild() {
        gen_ = appsGeneration();
        n_ = 0;
        for (int i = 0; i < appsCount(); ++i)
            if (strcmp(appAt(i)->category, cat_) == 0) idx_[n_++] = i;
        if (sel_ >= rows()) sel_ = 0;
    }
    int rows() const { return n_ + (strcmp(cat_, "game") == 0 ? 1 : 0); }
    char cat_[8], title_[16];
    int idx_[desk::kAppsMax];
    int n_ = 0, sel_ = 0;
    uint32_t gen_ = 0;
};

// ---------------------------------------------------------------- app screen

class AppScreen : public Screen {
public:
    const char *name() const override { return "app"; }
    bool isApp() const override { return true; }
    void event(const Event &e) override {
        if (e.key == Key::B && e.ev == Ev::Long) {
            app::stop("user exit (B hold)");
            pop();
        }
    }
    void tick(uint32_t) override {
        rt::Runtime &r = app::runtime();
        if (r.state() == rt::State::Failed) {
            char msg[320];
            snprintf(msg, sizeof(msg), "%s", r.error());
            char title[24];
            snprintf(title, sizeof(title), "%s", rt::failName(r.fail()));
            char id[41];
            snprintf(id, sizeof(id), "%s", r.spec().id);
            app::stop("failed");
            replace(makeError(title, id, msg));
            return;
        }
        if (r.exitRequested()) {
            app::stop("app called sys.exit()");
            pop();
        }
    }
    ~AppScreen() override {  // popped by home() or replaced: make sure the VM is gone
        if (app::active()) app::stop("screen closed");
    }
    void render(Arduino_GFX *, uint32_t) override {}
};

// ---------------------------------------------------------------- error / notice

class ErrorScreen : public Screen {
public:
    ErrorScreen(const char *title, const char *id, const char *msg) {
        snprintf(title_, sizeof(title_), "%s", title);
        snprintf(id_, sizeof(id_), "%s", id ? id : "");
        // keep only the first line of a traceback, it is what fits
        snprintf(msg_, sizeof(msg_), "%s", msg);
        char *tb = strstr(msg_, "\nstack traceback");
        if (tb) *tb = 0;
    }
    const char *name() const override { return "error"; }
    void event(const Event &e) override {
        if (e.key == Key::A && e.ev == Ev::Click && id_[0]) {
            char id[41];
            snprintf(id, sizeof(id), "%s", id_);
            pop();
            launchApp(id);
        } else if (e.key == Key::B) {
            pop();
        }
    }
    void render(Arduino_GFX *g, uint32_t) override {
        g->fillScreen(col::BG);
        g->fillRect(0, 0, 128, 13, col::BAD);
        char t[24];
        snprintf(t, sizeof(t), "APP ERROR: %.10s", title_);
        text(g, t, 3, 3, col::TEXT);
        const AppEntry *a = appFind(id_);
        text(g, a ? a->name : id_, 4, 18, col::ACCENT);
        textWrap(g, msg_, 4, 30, 20, 8, col::TEXT);
        drawFooter(g, id_[0] ? "A RETRY   B BACK" : "B BACK");
    }

private:
    char title_[24], id_[41], msg_[320];
};

class Notice : public Screen {
public:
    Notice(const char *title, const char *body) {
        snprintf(title_, sizeof(title_), "%s", title);
        snprintf(body_, sizeof(body_), "%s", body);
    }
    const char *name() const override { return "notice"; }
    void event(const Event &e) override {
        if (e.ev == Ev::Click || (e.key == Key::B && e.ev == Ev::Long)) pop();
    }
    void render(Arduino_GFX *g, uint32_t) override {
        g->fillScreen(col::BG);
        drawHeader(g, title_);
        textWrap(g, body_, 4, 20, 20, 9, col::TEXT);
        drawFooter(g, "ANY KEY: OK");
    }

private:
    char title_[24], body_[240];
};

// ---------------------------------------------------------------- settings

class Confirm : public Screen {
public:
    Confirm(const char *q, void (*fn)()) : fn_(fn) { snprintf(q_, sizeof(q_), "%s", q); }
    const char *name() const override { return "confirm"; }
    void event(const Event &e) override {
        if (e.key == Key::A && e.ev == Ev::Click) {
            void (*fn)() = fn_;
            pop();
            fn();
        } else if (e.key == Key::B) {
            pop();
        }
    }
    void render(Arduino_GFX *g, uint32_t) override {
        g->fillScreen(col::BG);
        drawHeader(g, "CONFIRM");
        textWrap(g, q_, 4, 30, 20, 5, col::TEXT);
        drawFooter(g, "A YES   B NO");
    }

private:
    char q_[96];
    void (*fn_)();
};

void doRestart() {
    Serial.println("[SYS] restart requested on device");
    delay(100);
    ESP.restart();
}

class Settings : public Screen {
public:
    const char *name() const override { return "settings"; }
    uint32_t refreshMs() const override { return 1000; }
    void event(const Event &e) override {
        if (e.key == Key::B && e.ev == Ev::Long) return pop();
        if (e.key == Key::B && e.ev == Ev::Click) sel_ = (sel_ + 1) % kN;
        else if (e.key == Key::A && e.ev == Ev::Long) sel_ = (sel_ + kN - 1) % kN;
        else if (e.key == Key::A && e.ev == Ev::Click) act();
    }
    void render(Arduino_GFX *g, uint32_t) override {
        static const char *rows[kN] = {"Wi-Fi", "Pair phone", "Brightness", "LED ring", "About", "Restart", "Screen off"};
        const sys::Settings s = sys::settingsGet();
        const sys::NetStatus n = sys::netStatus();
        char b[8], l[8], off[12];
        snprintf(b, sizeof(b), "%d%%", s.brightness);
        snprintf(l, sizeof(l), "%d", s.led_max);
        snprintf(off, sizeof(off), "%us", s.dim_after_s);
        const char *right[kN] = {sys::netStateName(n.state), "", b, l, "", "", off};
        g->fillScreen(col::BG);
        drawHeader(g, "SETTINGS");
        drawList(g, rows, right, kN, sel_, 16, 5);
        drawFooter(g, "A SELECT  B NEXT");
    }

private:
    static constexpr int kN = 7;
    void act() {
        sys::Settings s = sys::settingsGet();
        switch (sel_) {
            case 0: push(makeWifiInfo()); break;
            case 1:
                if (sys::authStartPairing(millis())) showPairCode();
                else toast("Pairing locked 1 min");
                break;
            case 2:
                s.brightness = s.brightness >= 100 ? 25 : (s.brightness < 25 ? 25 : (s.brightness / 25 + 1) * 25);
                sys::settingsPut(s);
                applySettings();
                break;
            case 3:
                s.led_max = s.led_max == 0 ? 40 : s.led_max < 80 ? 80 : s.led_max < 160 ? 160 : 0;
                sys::settingsPut(s);
                applySettings();
                break;
            case 4: push(makeAbout()); break;
            case 5: push(new Confirm("Restart the device now?", doRestart)); break;
            case 6:
                s.dim_after_s = s.dim_after_s < 300 ? 300 : s.dim_after_s < 600 ? 600 :
                    s.dim_after_s < 900 ? 900 : s.dim_after_s < 1800 ? 1800 : s.dim_after_s < 3600 ? 3600 : 0;
                sys::settingsPut(s); applySettings(); wake(); break;
        }
    }
    int sel_ = 0;
};

class WifiInfo : public Screen {
public:
    const char *name() const override { return "wifi"; }
    uint32_t refreshMs() const override { return 1000; }
    void event(const Event &e) override {
        if (e.key == Key::B) return pop();
        if (e.key == Key::A && e.ev == Ev::Click) {
            sys::netRequestAp();
            toast("Setup Wi-Fi started");
        }
    }
    void render(Arduino_GFX *g, uint32_t) override {
        const sys::NetStatus n = sys::netStatus();
        g->fillScreen(col::BG);
        drawHeader(g, "WI-FI");
        int y = 17;
        char line[40];
        snprintf(line, sizeof(line), "State: %s", sys::netStateName(n.state));
        text(g, line, 3, y, col::TEXT), y += 10;
        if (n.state == sys::NetState::Connected) {
            snprintf(line, sizeof(line), "%.20s", n.ssid);
            text(g, line, 3, y, col::MUTED), y += 10;
            text(g, n.ip, 3, y, col::ACCENT, 1), y += 10;
            text(g, "c6desk.local", 3, y, col::MUTED), y += 12;
        } else if (n.last_error[0]) {
            y += textWrap(g, n.last_error, 3, y, 20, 2, col::BAD) * 10;
        }
        if (n.ap_on) {
            text(g, "Phone: join Wi-Fi", 3, y, col::MUTED), y += 10;
            text(g, n.ap_ssid, 3, y, col::ACCENT), y += 10;
            snprintf(line, sizeof(line), "pass %s", n.ap_pass);
            text(g, line, 3, y, col::ACCENT), y += 10;
            snprintf(line, sizeof(line), "open %s", n.ap_ip);
            text(g, line, 3, y, col::TEXT), y += 10;
        }
        drawFooter(g, n.ap_on ? "B BACK" : "A SETUP  B BACK");
    }
};

class About : public Screen {
public:
    const char *name() const override { return "about"; }
    uint32_t refreshMs() const override { return 1000; }
    void event(const Event &e) override {
        if (e.key == Key::B) pop();
    }
    void render(Arduino_GFX *g, uint32_t) override {
        g->fillScreen(col::BG);
        drawHeader(g, "ABOUT");
        char l[32];
        int y = 17;
        snprintf(l, sizeof(l), "FW %s", sys::kFirmwareVersion);
        text(g, l, 3, y, col::TEXT), y += 10;
        snprintf(l, sizeof(l), "App API %d", rt::kApiVersion);
        text(g, l, 3, y, col::TEXT), y += 10;
        snprintf(l, sizeof(l), "Heap %uK max %uK", (unsigned)(heap_caps_get_free_size(MALLOC_CAP_DEFAULT) / 1024),
                 (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_DEFAULT) / 1024));
        text(g, l, 3, y, col::MUTED), y += 10;
        snprintf(l, sizeof(l), "Flash %uK/%uK", (unsigned)(sys::fsUsed() / 1024), (unsigned)(sys::fsTotal() / 1024));
        text(g, l, 3, y, col::MUTED), y += 10;
        snprintf(l, sizeof(l), "Apps %d", appsCount());
        text(g, l, 3, y, col::MUTED), y += 10;
        snprintf(l, sizeof(l), "Up %lus", (unsigned long)(millis() / 1000));
        text(g, l, 3, y, col::MUTED), y += 10;
        snprintf(l, sizeof(l), "Reset: %s", sys::bootInfo().reason_name);
        text(g, l, 3, y, col::MUTED), y += 10;
        snprintf(l, sizeof(l), "Battery raw %d", analogRead(0));
        text(g, l, 3, y, col::MUTED), y += 10;
        drawFooter(g, "B BACK");
    }
};

}  // namespace

Screen *makeLauncher() { return new Launcher(); }
Screen *makeAppList(const char *c, const char *t) { return new AppList(c, t); }
Screen *makeError(const char *t, const char *id, const char *m) { return new ErrorScreen(t, id, m); }
Screen *makeNotice(const char *t, const char *b) { return new Notice(t, b); }
Screen *makeSettings() { return new Settings(); }
Screen *makeWifiInfo() { return new WifiInfo(); }
Screen *makeAbout() { return new About(); }

namespace {
char s_confirm_id[41];
void launchConfirmed() { launchApp(s_confirm_id, true); }
}  // namespace

void launchApp(const char *id, bool confirmed) {
    const uint8_t crashes = sys::appCrashCount(id);
    if (crashes >= 3 && !confirmed) {
        snprintf(s_confirm_id, sizeof(s_confirm_id), "%s", id);
        char q[96];
        snprintf(q, sizeof(q), "%s crashed the device %u times. Open it anyway?", id, crashes);
        push(new Confirm(q, launchConfirmed));
        return;
    }
    char err[200];
    if (app::launch(id, err, sizeof(err))) {
        push(new AppScreen());
    } else {
        rt::Runtime &r = app::runtime();
        push(makeError(r.fail() != rt::Fail::None ? rt::failName(r.fail()) : "launch", id, err));
    }
}

}  // namespace ui
