#include "screens.h"
#include <time.h>
#include "../sys/clock.h"
#include "../sys/bus.h"
#include "../sys/net.h"
#include "../sys/settings.h"

namespace ui {
namespace {
class ResetRecovery : public Screen {
public:
    const char *name() const override { return "reset_failed"; }
    void event(const Event &e) override {
        if (e.key == Key::A && e.ev == Ev::Click) sys::busPost(sys::Cmd::Reboot);
    }
    void render(Arduino_GFX *g, uint32_t) override {
        g->fillScreen(col::BG); drawHeader(g, "RESET FAILED");
        textWrap(g, "Storage reset failed. Wi-Fi and apps are off. Restart to retry the pending erase.",
            4, 24, 20, 8, col::TEXT);
        drawFooter(g, "A RETRY");
    }
};
class ClockScreen : public Screen {
public:
    const char *name() const override { return "clock"; }
    int ledSlot() const override { return 0; }
    uint32_t refreshMs() const override { return 1000; }
    void event(const Event &e) override {
        if (e.key == Key::B && e.ev == Ev::Long) { pop(); return; }
        if (e.key == Key::A && e.ev == Ev::Click) push(makeTimer());
        if (e.key == Key::B && e.ev == Ev::Click) push(makeSettings());
    }
    void render(Arduino_GFX *g, uint32_t) override {
        g->fillScreen(col::BG); drawHeader(g, "CLOCK");
        const auto settings = sys::settingsGet();
        struct tm local;
        if (!sys::clockLocal(&local)) {
            textCenter(g, "--:--", 38, col::TEXT, 3);
            textCenter(g, "NO TIME", 72, col::BAD);
            textCenter(g, "Use phone Settings", 88, col::MUTED);
        } else {
            char time[12], date[24];
            strftime(time, sizeof(time), settings.clock_24h ? "%H:%M" : "%I:%M", &local);
            strftime(date, sizeof(date), "%a %d %b", &local);
            textCenter(g, time, 35, col::TEXT, 3);
            textCenter(g, date, 66, col::ACCENT);
            char detail[24];
            snprintf(detail, sizeof(detail), "%02d %s  %s", local.tm_sec,
                settings.clock_24h ? "SEC" : (local.tm_hour < 12 ? "AM" : "PM"), sys::clockSourceName());
            textCenter(g, detail, 81, col::MUTED);
            char zone[21]; snprintf(zone, sizeof(zone), "%.20s", settings.tz_name);
            textCenter(g, zone, 94, col::MUTED);
        }
        drawFooter(g, "A TIMER  B SETTINGS");
    }
};
}
Screen *makeResetRecovery() { return new ResetRecovery; }
Screen *makeClock() { return new ClockScreen; }
}  // namespace ui
