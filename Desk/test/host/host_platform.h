// Host (macOS/Linux) implementations of rt::Gfx and rt::Platform for tests.
#pragma once

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <string>
#include <vector>

#include "../../DeskOS/src/rt/rt_platform.h"

struct HostGfx : rt::Gfx {
    uint16_t fb[128 * 128] = {};
    int calls = 0;
    std::string last_text;
    int width() const override { return 128; }
    int height() const override { return 128; }
    void put(int x, int y, uint16_t c) {
        if (x >= 0 && y >= 0 && x < 128 && y < 128) fb[y * 128 + x] = c;
    }
    void fillScreen(uint16_t c) override {
        ++calls;
        for (auto &p : fb) p = c;
    }
    void pixel(int x, int y, uint16_t c) override { ++calls, put(x, y, c); }
    void hline(int x, int y, int w, uint16_t c) override { fillRect(x, y, w, 1, c); }
    void vline(int x, int y, int h, uint16_t c) override { fillRect(x, y, 1, h, c); }
    void line(int, int, int, int, uint16_t) override { ++calls; }
    void rect(int, int, int, int, uint16_t) override { ++calls; }
    void fillRect(int x, int y, int w, int h, uint16_t c) override {
        ++calls;
        for (int yy = y < 0 ? 0 : y; yy < y + h && yy < 128; ++yy)
            for (int xx = x < 0 ? 0 : x; xx < x + w && xx < 128; ++xx) put(xx, yy, c);
    }
    void roundRect(int, int, int, int, int, uint16_t) override { ++calls; }
    void fillRoundRect(int x, int y, int w, int h, int, uint16_t c) override { fillRect(x, y, w, h, c); }
    void circle(int, int, int, uint16_t) override { ++calls; }
    void fillCircle(int, int, int, uint16_t) override { ++calls; }
    void tri(int, int, int, int, int, int, uint16_t) override { ++calls; }
    void fillTri(int, int, int, int, int, int, uint16_t) override { ++calls; }
    void text(const char *s, int, int, uint16_t, int) override {
        ++calls;
        last_text = s;
    }
    void bitmap(int x, int y, const uint16_t *px, int w, int h, bool use_key, uint16_t key) override {
        ++calls;
        for (int yy = 0; yy < h; ++yy)
            for (int xx = 0; xx < w; ++xx) {
                const uint16_t c = px[yy * w + xx];
                if (!use_key || c != key) put(x + xx, y + yy, c);
            }
    }
};

struct HostPlatform : rt::Platform {
    std::vector<std::string> logs;
    uint8_t led[8][3] = {};
    int led_calls = 0, led_fx_calls = 0, led_flash_calls = 0;
    desk::FxSpec led_base{desk::Fx::Raw,{},255,0,0,0,0,0};
    std::vector<desk::FxSpec> led_flashes;
    int64_t fake_us = -1;
    size_t free_heap = 300 * 1024;
    bool time_valid = false;
    uint32_t rng = 12345;
    bool echo = false;

    int64_t nowUs() override {
        if (fake_us >= 0) return fake_us;
        timespec ts;
        clock_gettime(CLOCK_MONOTONIC, &ts);
        return (int64_t)ts.tv_sec * 1000000 + ts.tv_nsec / 1000 + offset_us;
    }
    int64_t offset_us = 0;
    uint32_t random32() override {
        rng = rng * 1664525u + 1013904223u;
        return rng;
    }
    bool wallTime(int *y, int *mo, int *d, int *h, int *mi, int *s, int *wd) override {
        if (!time_valid) return false;
        *y = 2026, *mo = 12, *d = 6, *h = 15, *mi = 30, *s = 0, *wd = 0;
        return true;
    }
    void appLog(const char *app, const char *msg) override {
        logs.push_back(std::string(app) + ": " + msg);
        if (echo) fprintf(stderr, "  [app %s] %s\n", app, msg);
    }
    void ledSet(int slot, uint8_t r, uint8_t g, uint8_t b) override {
        ++led_calls; led_base.fx = desk::Fx::Raw;
        led[slot][0] = r, led[slot][1] = g, led[slot][2] = b;
    }
    void ledClear() override {
        ++led_calls; led_base.fx = desk::Fx::Raw;
        memset(led, 0, sizeof(led));
    }
    void ledFx(const desk::FxSpec &spec) override {
        ++led_calls; ++led_fx_calls; led_base=spec;
        led_base.start_ms=(uint32_t)(nowUs()/1000);
    }
    void ledFlash(const desk::FxSpec &spec) override {
        ++led_calls; ++led_flash_calls;
        auto s=spec; s.start_ms=(uint32_t)(nowUs()/1000); led_flashes.push_back(s);
    }
    size_t freeHeap() override { return free_heap; }
    bool logged(const char *needle) const {
        for (auto &l : logs)
            if (l.find(needle) != std::string::npos) return true;
        return false;
    }
};
