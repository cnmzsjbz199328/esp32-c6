#include "screens.h"

#include <Arduino.h>
#include <WiFi.h>
#include <esp_heap_caps.h>
#include <string.h>

#include "../app/host.h"
#include "../core/repo.h"
#include "../hal/display.h"
#include "../sys/auth.h"
#include "../sys/net.h"
#include "../sys/settings.h"
#include "../sys/storage.h"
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

void tile(Arduino_GFX *g, int cx, int cy, int size, uint16_t bg, Icon ic, char letter) {
    g->fillRoundRect(cx - size / 2, cy - size / 2, size, size, size / 5, bg);
    if (ic == Icon::Letter) drawIcon(g, ic, cx, cy, size, col::TEXT, letter);
    else drawIcon(g, ic, cx, cy, size * 6 / 10, 0xFFFF);
}

// ---------------------------------------------------------------- launcher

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

class Launcher : public Screen {
public:
    const char *name() const override { return "launcher"; }
    uint32_t refreshMs() const override { return 1000; }
    int ledSlot() const override { return sel_; }
    void event(const Event &e) override {
        if (e.key == Key::B && e.ev == Ev::Click) sel_ = (sel_ + 1) % kNItems;
        else if (e.key == Key::A && e.ev == Ev::Long) sel_ = (sel_ + kNItems - 1) % kNItems;
        else if (e.key == Key::A && e.ev == Ev::Click) open();
        Serial.printf("[UI] launcher -> %s\n", kItems[sel_].name);
        push_led();
    }
    void render(Arduino_GFX *g, uint32_t) override {
        g->fillScreen(col::BG);
        drawHeader(g, "DESK");
        const int prev = (sel_ + kNItems - 1) % kNItems, next = (sel_ + 1) % kNItems;
        tile(g, 8, 54, 34, dim(kItems[prev].color), kItems[prev].icon, 0);
        tile(g, 120, 54, 34, dim(kItems[next].color), kItems[next].icon, 0);
        tile(g, 64, 52, 54, kItems[sel_].color, kItems[sel_].icon, 0);
        textCenter(g, kItems[sel_].name, 86, col::TEXT, 2);
        for (int i = 0; i < kNItems; ++i)
            g->fillCircle(64 - (kNItems - 1) * 4 + i * 8, 108, i == sel_ ? 2 : 1, i == sel_ ? col::ACCENT : col::LINE);
        drawFooter(g, "A OPEN   B NEXT");
    }

private:
    static uint16_t dim(uint16_t c) { return (c >> 1) & 0x7BEF; }
    void push_led() { dirty(); }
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
    int ledSlot() const override { return n_ ? sel_ % 8 : -1; }
    void event(const Event &e) override {
        if (e.key == Key::B && e.ev == Ev::Long) return pop();
        if (!n_) return;
        if (e.key == Key::B && e.ev == Ev::Click) sel_ = (sel_ + 1) % n_;
        else if (e.key == Key::A && e.ev == Ev::Long) sel_ = (sel_ + n_ - 1) % n_;
        else if (e.key == Key::A && e.ev == Ev::Click) launchApp(appAt(idx_[sel_])->id);
    }
    void render(Arduino_GFX *g, uint32_t) override {
        g->fillScreen(col::BG);
        drawHeader(g, title_);
        if (!n_) {
            textWrap(g, "No apps here yet. Install from the phone page or the STORE.", 6, 34, 19, 6, col::MUTED);
            drawFooter(g, "B HOLD: BACK");
            return;
        }
        int first = sel_ - 2;
        if (first > n_ - 4) first = n_ - 4;
        if (first < 0) first = 0;
        for (int i = 0; i < 4 && first + i < n_; ++i) {
            const AppEntry *a = appAt(idx_[first + i]);
            const int y = 17 + i * 25;
            const bool on = first + i == sel_;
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
        if (sel_ >= n_) sel_ = 0;
    }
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
        static const char *rows[kN] = {"Wi-Fi", "Pair phone", "Brightness", "LED ring", "About", "Restart"};
        const sys::Settings s = sys::settingsGet();
        const sys::NetStatus n = sys::netStatus();
        char b[8], l[8];
        snprintf(b, sizeof(b), "%d%%", s.brightness);
        snprintf(l, sizeof(l), "%d", s.led_max);
        const char *right[kN] = {sys::netStateName(n.state), "", b, l, "", ""};
        g->fillScreen(col::BG);
        drawHeader(g, "SETTINGS");
        drawList(g, rows, right, kN, sel_, 16, 5);
        drawFooter(g, "A SELECT  B NEXT");
    }

private:
    static constexpr int kN = 6;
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
