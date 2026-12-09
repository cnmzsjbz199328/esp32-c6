#include "host.h"

#include <Arduino.h>
#include <esp_heap_caps.h>
#include <esp_random.h>
#include <esp_timer.h>
#include <string.h>

#include "../core/repo.h"
#include "../core/budget_tick.h"
#include "../hal/display.h"
#include "../hal/leds.h"
#include "../sys/clock.h"
#include "../sys/storage.h"

namespace app {

namespace {

class DeviceGfx : public rt::Gfx {
public:
    Arduino_GFX *g() const { return hal::gfx(); }
    int width() const override { return 128; }
    int height() const override { return 128; }
    void fillScreen(uint16_t c) override { g()->fillScreen(c); }
    void pixel(int x, int y, uint16_t c) override { g()->drawPixel(x, y, c); }
    void hline(int x, int y, int w, uint16_t c) override { g()->drawFastHLine(x, y, w, c); }
    void vline(int x, int y, int h, uint16_t c) override { g()->drawFastVLine(x, y, h, c); }
    void line(int x0, int y0, int x1, int y1, uint16_t c) override {
        // clip to a margin around the screen first: Bresenham walks the whole length
        if (!clipLine(x0, y0, x1, y1)) return;
        g()->drawLine(x0, y0, x1, y1, c);
    }
    void rect(int x, int y, int w, int h, uint16_t c) override { g()->drawRect(x, y, w, h, c); }
    void fillRect(int x, int y, int w, int h, uint16_t c) override { g()->fillRect(x, y, w, h, c); }
    void roundRect(int x, int y, int w, int h, int r, uint16_t c) override { g()->drawRoundRect(x, y, w, h, r, c); }
    void fillRoundRect(int x, int y, int w, int h, int r, uint16_t c) override {
        g()->fillRoundRect(x, y, w, h, r, c);
    }
    void circle(int x, int y, int r, uint16_t c) override {
        if (offscreen(x - r, y - r, 2 * r + 1, 2 * r + 1)) return;
        g()->drawCircle(x, y, r, c);
    }
    void fillCircle(int x, int y, int r, uint16_t c) override {
        if (offscreen(x - r, y - r, 2 * r + 1, 2 * r + 1)) return;
        g()->fillCircle(x, y, r, c);
    }
    void tri(int x0, int y0, int x1, int y1, int x2, int y2, uint16_t c) override {
        line(x0, y0, x1, y1, c), line(x1, y1, x2, y2, c), line(x2, y2, x0, y0, c);
    }
    void fillTri(int x0, int y0, int x1, int y1, int x2, int y2, uint16_t c) override {
        const int minx = min(x0, min(x1, x2)), maxx = max(x0, max(x1, x2));
        const int miny = min(y0, min(y1, y2)), maxy = max(y0, max(y1, y2));
        if (offscreen(minx, miny, maxx - minx + 1, maxy - miny + 1)) return;
        g()->fillTriangle(x0, y0, x1, y1, x2, y2, c);
    }
    void text(const char *s, int x, int y, uint16_t c, int size) override {
        Arduino_GFX *t = g();
        t->setTextWrap(false);
        t->setTextSize(size);
        t->setTextColor(c);
        t->setCursor(x, y);
        t->print(s);
    }
    void bitmap(int x, int y, const uint16_t *px, int w, int h, bool use_key, uint16_t key) override {
        if (offscreen(x, y, w, h)) return;
        if (use_key) g()->draw16bitRGBBitmapWithTranColor(x, y, const_cast<uint16_t *>(px), key, w, h);
        else g()->draw16bitRGBBitmap(x, y, px, w, h);
    }

private:
    static bool offscreen(int x, int y, int w, int h) { return x >= 128 || y >= 128 || x + w <= 0 || y + h <= 0; }
    static int code(int x, int y) {
        return (x < -1 ? 1 : 0) | (x > 128 ? 2 : 0) | (y < -1 ? 4 : 0) | (y > 128 ? 8 : 0);
    }
    // Cohen-Sutherland against [-1, 128]^2
    static bool clipLine(int &x0, int &y0, int &x1, int &y1) {
        int c0 = code(x0, y0), c1 = code(x1, y1);
        for (int iter = 0; iter < 8; ++iter) {
            if (!(c0 | c1)) return true;
            if (c0 & c1) return false;
            const int c = c0 ? c0 : c1;
            int64_t x = 0, y = 0;
            const int64_t dx = x1 - x0, dy = y1 - y0;
            if (c & 8) x = x0 + dx * (128 - y0) / (dy ? dy : 1), y = 128;
            else if (c & 4) x = x0 + dx * (-1 - y0) / (dy ? dy : 1), y = -1;
            else if (c & 2) y = y0 + dy * (128 - x0) / (dx ? dx : 1), x = 128;
            else y = y0 + dy * (-1 - x0) / (dx ? dx : 1), x = -1;
            if (c == c0) x0 = (int)x, y0 = (int)y, c0 = code(x0, y0);
            else x1 = (int)x, y1 = (int)y, c1 = code(x1, y1);
        }
        return false;
    }
};

class DevicePlatform : public rt::Platform {
public:
    int64_t nowUs() override { return esp_timer_get_time(); }
    void armBudget(int64_t deadline_us) override {
        static_assert(configTICK_RATE_HZ == 1000, "Desk budget checks require 1 ms ticks");
        // Read ticks first: a preemption before reading real time can only
        // shorten the budget. Subtract one tick for conservative quantization.
        const TickType_t tick = xTaskGetTickCount();
        const int64_t remaining = deadline_us - esp_timer_get_time();
        deadline_tick_ = desk::budgetTick(tick, remaining);
    }
    bool budgetExpired(int64_t) override {
        return desk::budgetTickExpired(xTaskGetTickCount(), deadline_tick_);
    }
    uint32_t random32() override { return esp_random(); }
    bool wallTime(int *y, int *mo, int *d, int *h, int *mi, int *s, int *wd) override {
        struct tm t;
        if (!sys::clockLocal(&t)) return false;
        *y = t.tm_year + 1900, *mo = t.tm_mon + 1, *d = t.tm_mday, *h = t.tm_hour, *mi = t.tm_min, *s = t.tm_sec;
        *wd = t.tm_wday;
        return true;
    }
    void appLog(const char *app_id, const char *msg) override;
    void ledSet(int slot, uint8_t r, uint8_t g, uint8_t b) override { hal::ledSet(hal::LED_APP, slot, r, g, b); }
    void ledClear() override { hal::ledClear(hal::LED_APP); }
    void ledFx(const desk::FxSpec &spec) override {
        auto s = spec; s.start_ms = millis(); hal::ledFx(hal::LED_APP,s);
    }
    void ledFlash(const desk::FxSpec &spec) override {
        auto s = spec; s.start_ms = millis(); hal::ledFlash(hal::LED_APP,s);
    }
    size_t freeHeap() override { return heap_caps_get_free_size(MALLOC_CAP_DEFAULT); }
private:
    TickType_t deadline_tick_ = 0;
};

DeviceGfx s_gfx;
DevicePlatform s_plat;
rt::Runtime s_rt(&s_gfx, &s_plat);
char s_name[17] = {};
bool s_active = false;
uint32_t s_last_frame = 0;
uint32_t s_pending_key_edge = 0;  // oldest unrendered key edge
struct KeyBatch { uint32_t id = 0, first = 0, last = 0, count = 0; };
KeyBatch s_measured[4];
Perf s_perf;
// app log ring
constexpr int kLogLines = 16;
char s_log[kLogLines][136];
int s_log_head = 0, s_log_count = 0;

void DevicePlatform::appLog(const char *app_id, const char *msg) {
    Serial.printf("[APP %s] %s\n", app_id, msg);
    snprintf(s_log[s_log_head], sizeof(s_log[0]), "%s: %s", app_id, msg);
    s_log_head = (s_log_head + 1) % kLogLines;
    if (s_log_count < kLogLines) ++s_log_count;
}

void resetPerf(uint32_t now) {
    s_perf = Perf();
    s_perf.window_ms = now;
}
}  // namespace

bool launch(const char *id, char *err, size_t errlen) {
    stop("launch another");
    desk::Manifest *m = new desk::Manifest();
    desk::AppMeta meta;
    if (!m || !desk::repoLoad(sys::kFsRoot, id, m, &meta)) {
        delete m;
        snprintf(err, errlen, "app '%s' is not installed or its manifest is invalid", id);
        return false;
    }
    rt::AppSpec spec;
    snprintf(spec.id, sizeof(spec.id), "%s", m->id);
    snprintf(spec.version, sizeof(spec.version), "%s", m->version);
    snprintf(spec.app_dir, sizeof(spec.app_dir), "%s/apps/%s", sys::kFsRoot, m->id);
    snprintf(spec.data_dir, sizeof(spec.data_dir), "%s/data/%s", sys::kFsRoot, m->id);
    snprintf(spec.entry, sizeof(spec.entry), "%s", m->entry);
    spec.mem_limit = m->mem_kb * 1024;
    spec.storage_limit = m->storage_kb * 1024;
    spec.caps = (m->caps & desk::kCapLed) ? (uint32_t)rt::CAP_LED : 0u;
    spec.api = m->api;
    snprintf(s_name, sizeof(s_name), "%s", m->name);
    delete m;

    hal::ledReset(hal::LED_APP);
    hal::ledActive(hal::LED_APP, true);
    hal::ledActive(hal::LED_SYSTEM, false);
    sys::bootGuardAppStarted(spec.id);
    const uint32_t heap0 = heap_caps_get_free_size(MALLOC_CAP_DEFAULT);
    const bool ok = s_rt.start(spec);
    Serial.printf("[RT] start %s %s: %s init=%u us mem=%u/%u heap %u -> %u\n", spec.id, spec.version,
                  ok ? "ok" : rt::failName(s_rt.fail()), (unsigned)s_rt.stats().init_us,
                  (unsigned)s_rt.stats().mem_used, (unsigned)spec.mem_limit, (unsigned)heap0,
                  (unsigned)heap_caps_get_free_size(MALLOC_CAP_DEFAULT));
    if (!ok) {
        snprintf(err, errlen, "%s", s_rt.error());
        char line[200];
        snprintf(line, sizeof(line), "%s %s: %.150s", spec.version, rt::failName(s_rt.fail()), s_rt.error());
        desk::repoLogError(sys::kFsRoot, spec.id, line);
        sys::bootGuardAppStopped();
        s_rt.stop();
        hal::ledReset(hal::LED_APP);
        return false;
    }
    s_active = true;
    s_pending_key_edge = 0;
    for (auto &batch : s_measured) batch = KeyBatch();
    s_last_frame = millis();
    resetPerf(s_last_frame);
    return true;
}

void stop(const char *why) {
    if (!s_active && s_rt.state() == rt::State::Idle) return;
    const bool failed = s_rt.state() == rt::State::Failed;
    char id[41];
    snprintf(id, sizeof(id), "%s", s_rt.spec().id);
    s_rt.stop();
    s_active = false;
    hal::ledReset(hal::LED_APP);
    sys::bootGuardAppStopped();
    Serial.printf("[RT] stop %s (%s)%s heap %u\n", id, why, failed ? " after failure" : "",
                  (unsigned)heap_caps_get_free_size(MALLOC_CAP_DEFAULT));
}

bool active() { return s_active && (s_rt.state() == rt::State::Running || s_rt.state() == rt::State::Paused); }
rt::Runtime &runtime() { return s_rt; }
const char *activeId() { return s_active ? s_rt.spec().id : ""; }
const char *activeName() { return s_name; }

bool frameDue(uint32_t now) {
    if (!s_active || s_rt.state() != rt::State::Running) return false;
    const uint32_t period = 1000u / (uint32_t)s_rt.fpsTarget();
    return now - s_last_frame >= period;
}

void runFrame(uint32_t now) {
    const uint32_t dt = now - s_last_frame;
    s_last_frame = now;
    s_rt.frame(dt);
    const rt::Stats &st = s_rt.stats();
    ++s_perf.frames;
    s_perf.upd_sum += st.update_us_last;
    s_perf.drw_sum += st.draw_us_last;
    if (st.update_us_last > s_perf.upd_max) s_perf.upd_max = st.update_us_last;
    if (st.draw_us_last > s_perf.drw_max) s_perf.drw_max = st.draw_us_last;
    if (s_rt.state() == rt::State::Failed) {
        char line[200];
        snprintf(line, sizeof(line), "%s %s: %.150s", s_rt.spec().version, rt::failName(s_rt.fail()), s_rt.error());
        desk::repoLogError(sys::kFsRoot, s_rt.spec().id, line);
    }
}

void noteFlush(uint32_t flush_us) {
    s_perf.fl_sum += flush_us;
    if (flush_us > s_perf.fl_max) s_perf.fl_max = flush_us;
    if (s_pending_key_edge) {
        const uint32_t lat = millis() - s_pending_key_edge;
        if (lat > s_perf.key_lat_max) s_perf.key_lat_max = lat;
        s_pending_key_edge = 0;
    }
    for (auto &b : s_measured) {
        if (!b.count) continue;
        const uint32_t done = millis();
        // A complete record fits one 64-byte USB packet even at uint32 limits.
        Serial.printf("[K] %u %u %u %u %u %u\n",
                      (unsigned)b.id, (unsigned)b.first, (unsigned)b.last,
                      (unsigned)done, (unsigned)b.count, (unsigned)(done - b.first));
        b.count = b.first = 0;
    }
}

void key(char k, const char *kind, uint32_t edge_ms, uint32_t measurement) {
    if (!s_active) return;
    if (!s_pending_key_edge) s_pending_key_edge = edge_ms ? edge_ms : 1;
    if (measurement) {
        KeyBatch *slot = nullptr;
        for (auto &b : s_measured) if (b.id == measurement) { slot = &b; break; }
        if (!slot) for (auto &b : s_measured) if (!b.count) { b = KeyBatch(); b.id = measurement; slot = &b; break; }
        if (slot && edge_ms != slot->last) {
            if (!slot->count) slot->first = edge_ms;
            slot->last = edge_ms;
            ++slot->count;
        }
    }
    s_rt.key(k, kind);
    if (s_rt.state() == rt::State::Failed) {
        char line[200];
        snprintf(line, sizeof(line), "%s %s: %.150s", s_rt.spec().version, rt::failName(s_rt.fail()), s_rt.error());
        desk::repoLogError(sys::kFsRoot, s_rt.spec().id, line);
    }
}

void setHeld(bool a, bool b) { s_rt.setHeld(a, b); }

const Perf &perf() { return s_perf; }

void perfLog(uint32_t now, bool force) {
    if (!s_active) return;
    const int32_t span = (int32_t)(now - s_perf.window_ms);
    if (!force && span < 5000) return;
    if (span < 1000 || !s_perf.frames) {
        if (force) resetPerf(now);
        return;
    }
    const uint32_t n = s_perf.frames ? s_perf.frames : 1;
    s_perf.fps10 = (uint32_t)((uint64_t)s_perf.frames * 10000u / (uint32_t)span);
    s_perf.upd_avg = (uint32_t)(s_perf.upd_sum / n);
    s_perf.drw_avg = (uint32_t)(s_perf.drw_sum / n);
    s_perf.fl_avg = (uint32_t)(s_perf.fl_sum / n);
    const rt::Stats &st = s_rt.stats();
    static uint32_t sequence = 0;
    ++sequence;
    Serial.printf("[PF] %u %u %u %u %u %u %u\n", (unsigned)sequence, (unsigned)s_perf.frames,
                  (unsigned)span, (unsigned)s_perf.upd_avg, (unsigned)s_perf.drw_avg,
                  (unsigned)s_perf.fl_avg, (unsigned)s_perf.key_lat_max);
    Serial.printf("[PH] %u %u %u %u %u %u %u\n", (unsigned)sequence,
                  (unsigned)heap_caps_get_free_size(MALLOC_CAP_DEFAULT),
                  (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_DEFAULT),
                  (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_DEFAULT),
                  (unsigned)st.mem_used, (unsigned)st.mem_limit, (unsigned)st.mem_peak);
    Serial.printf(
        "[PERF] %s fps=%u.%u update avg=%u max=%u draw avg=%u max=%u flush avg=%u max=%u us key_lat_max=%u ms "
        "lua=%u/%u peak=%u heap free=%u max_alloc=%u min_free=%u frames=%u window_ms=%u\n",
        s_rt.spec().id, (unsigned)(s_perf.fps10 / 10), (unsigned)(s_perf.fps10 % 10), (unsigned)s_perf.upd_avg,
        (unsigned)s_perf.upd_max, (unsigned)s_perf.drw_avg, (unsigned)s_perf.drw_max, (unsigned)s_perf.fl_avg,
        (unsigned)s_perf.fl_max, (unsigned)s_perf.key_lat_max, (unsigned)st.mem_used, (unsigned)st.mem_limit,
        (unsigned)st.mem_peak, (unsigned)heap_caps_get_free_size(MALLOC_CAP_DEFAULT),
        (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_DEFAULT),
        (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_DEFAULT), (unsigned)s_perf.frames, (unsigned)span);
    const Perf keep = s_perf;
    resetPerf(millis());
    s_perf.fps10 = keep.fps10;
    s_perf.upd_avg = keep.upd_avg, s_perf.drw_avg = keep.drw_avg, s_perf.fl_avg = keep.fl_avg;
}

size_t recentLog(char *out, size_t cap) {
    size_t n = 0;
    out[0] = 0;
    for (int i = 0; i < s_log_count; ++i) {
        const int idx = (s_log_head - s_log_count + i + kLogLines) % kLogLines;
        const int w = snprintf(out + n, cap - n, "%s\n", s_log[idx]);
        if (w < 0 || (size_t)w >= cap - n) break;
        n += (size_t)w;
    }
    return n;
}

}  // namespace app
