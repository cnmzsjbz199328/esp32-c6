#include "screens.h"
#include <esp_timer.h>
#include "../app/host.h"
#include "../sys/timer.h"

namespace ui {
namespace {
const char *phaseTitle() {
    using P = desk::Timer::Phase;
    switch (sys::timerModel().phase()) {
        case P::Focus: return "FOCUS";
        case P::ShortBreak: return "SHORT BREAK";
        case P::LongBreak: return "LONG BREAK";
        default: return "COUNTDOWN";
    }
}
class TimerScreen : public Screen {
public:
    const char *name() const override { return "timer"; }
    int ledSlot() const override { return 1; }
    bool ledFx(desk::FxSpec *out, uint32_t) const override {
        const auto &m = sys::timerModel();
        using S = desk::Timer::State;
        if (m.state() != S::Running && m.state() != S::Paused) return false;
        const uint64_t total = m.total();
        const uint64_t left = m.remaining(esp_timer_get_time());
        *out = {desk::Fx::Progress, desk::kLedAccent,
            m.state() == S::Paused ? desk::kLvlDim : desk::kLvlFocus, 0,
            (uint16_t)(!total ? 0 : left >= total ? 32768 : left * 32768 / total), 0, 0, 0};
        return true;
    }
    uint32_t refreshMs() const override { return 200; }
    void event(const Event &e) override {
        if (e.key == Key::B && e.ev == Ev::Long) { pop(); return; }
        if (e.key == Key::A && e.ev == Ev::Click) sys::timerCommand("start");
        if (e.key == Key::A && e.ev == Ev::Long) sys::timerCommand("cancel");
        if (e.key == Key::B && e.ev == Ev::Click) {
            using S = desk::Timer::State;
            if (sys::timerModel().state() == S::Idle)
                sys::timerCommand(sys::timerModel().phase() == desk::Timer::Phase::Countdown ? "pomodoro" : "countdown");
            else toast("Hold A to cancel");
        }
    }
    void render(Arduino_GFX *g, uint32_t) override {
        g->fillScreen(col::BG); drawHeader(g, "TIMER");
        textCenter(g, phaseTitle(), 24, col::ACCENT);
        const auto &m = sys::timerModel();
        const auto seconds = (m.remaining(esp_timer_get_time()) + 999999) / 1000000;
        char buf[24]; snprintf(buf, sizeof(buf), "%02u:%02u", (unsigned)(seconds / 60), (unsigned)(seconds % 60));
        textCenter(g, buf, 46, col::TEXT, 3);
        static const char *states[] = {"READY", "RUNNING", "PAUSED", "TIME UP"};
        textCenter(g, states[(unsigned)m.state()], 76, col::MUTED);
        if (sys::timerUnknownElapsed()) textCenter(g, "POWER GAP UNKNOWN", 90, col::BAD);
        else textCenter(g, "B MODE / HOLD A RESET", 90, col::MUTED);
        drawFooter(g, "A START/PAUSE  B BACK");
    }
};
class TimerAlarm : public Screen {
public:
    TimerAlarm() {
        snprintf(title_, sizeof(title_), "%s", phaseTitle());
        if (app::runtime().state() == rt::State::Running) {
            app::runtime().pause(); paused_ = app::runtime().state() == rt::State::Paused;
        }
    }
    ~TimerAlarm() override {
        if (sys::timerAlert()) sys::timerCommand("ack");
        if (paused_ && app::runtime().state() == rt::State::Paused) app::runtime().resume();
    }
    const char *name() const override { return "timer_alarm"; }
    uint32_t refreshMs() const override { return 250; }
    void event(const Event &e) override {
        if (e.ev == Ev::Click || e.ev == Ev::Long) { sys::timerCommand("ack"); pop(); }
    }
    void tick(uint32_t) override { if (!sys::timerAlert()) pop(); }
    void render(Arduino_GFX *g, uint32_t now) override {
        g->fillScreen(col::BG); drawHeader(g, "TIMER FINISHED");
        g->drawCircle(64, 52, 23, (now / 500) % 2 ? col::ACCENT : col::OK);
        textCenter(g, "TIME UP", 47, col::TEXT, 2);
        textCenter(g, title_, 85, col::ACCENT);
        drawFooter(g, "A / B DISMISS");
    }
private:
    bool paused_ = false;
    char title_[16];
};
}
Screen *makeTimer() { return new TimerScreen; }
void showTimerAlarm() { wake(); push(new TimerAlarm); }
}  // namespace ui
