// Monotonic timer model. All timestamps are microseconds; no wall clock input.
#pragma once
#include <stdint.h>

namespace desk {
class Timer {
public:
    enum class Phase : uint8_t { Countdown, Focus, ShortBreak, LongBreak };
    enum class State : uint8_t { Idle, Running, Paused, Alarm };
    struct Config {
        uint32_t countdown_s = 300, focus_s = 1500, short_s = 300, long_s = 900;
        uint8_t cycles = 4;
        bool auto_next = true;
    };
    struct Snapshot {
        uint64_t remaining_us;
        uint32_t completed;
        uint8_t phase, state;
        uint64_t total_us; // 0 only when migrating an older snapshot
    };
    Config config;
    State state() const { return state_; }
    Phase phase() const { return phase_; }
    uint64_t total() const { return total_; }
    uint32_t completed() const { return completed_; }
    uint64_t remaining(uint64_t now) const {
        return state_ == State::Running ? (now < deadline_ ? deadline_ - now : 0) : left_;
    }
    void select(bool pomodoro) {
        state_ = State::Idle; phase_ = pomodoro ? Phase::Focus : Phase::Countdown;
        completed_ = 0; total_ = left_ = duration();
    }
    void toggle(uint64_t now) {
        tick(now);
        if (state_ == State::Alarm) { acknowledge(now); return; }
        if (state_ == State::Running) {
            left_ = remaining(now); state_ = State::Paused;
        } else {
            if (state_ == State::Idle) total_ = left_ = duration();
            deadline_ = now + left_; state_ = State::Running;
        }
    }
    void cancel() { select(phase_ != Phase::Countdown); }
    bool tick(uint64_t now) {
        if (state_ != State::Running || now < deadline_) return false;
        left_ = 0; state_ = State::Alarm;
        if (phase_ == Phase::Focus) ++completed_;
        return true;
    }
    void acknowledge(uint64_t now) {
        if (state_ != State::Alarm) return;
        if (phase_ == Phase::Countdown) { state_ = State::Idle; total_ = left_ = duration(); return; }
        phase_ = phase_ == Phase::Focus
            ? (completed_ % (config.cycles ? config.cycles : 1) == 0 ? Phase::LongBreak : Phase::ShortBreak)
            : Phase::Focus;
        total_ = left_ = duration();
        state_ = config.auto_next ? State::Running : State::Paused;
        deadline_ = now + left_;
    }
    Snapshot snapshot(uint64_t now) const {
        return {remaining(now), completed_, (uint8_t)phase_, (uint8_t)state_, total_};
    }
    bool restore(const Snapshot &s, uint64_t now, uint64_t elapsed, bool continuous) {
        if (s.phase > 3 || s.state > 3 || s.remaining_us > 86400000000ULL ||
            s.total_us > 86400000000ULL || (s.total_us && s.remaining_us > s.total_us)) return false;
        phase_ = (Phase)s.phase; state_ = (State)s.state; completed_ = s.completed;
        left_ = s.remaining_us;
        total_ = s.total_us ? s.total_us : (left_ > duration() ? left_ : duration());
        if (state_ == State::Running) {
            if (continuous) {
                deadline_ = now + (elapsed < left_ ? left_ - elapsed : 0);
                tick(now);
            } else state_ = State::Paused;
        }
        return true;
    }
private:
    uint64_t duration() const {
        const uint32_t s = phase_ == Phase::Countdown ? config.countdown_s :
            phase_ == Phase::Focus ? config.focus_s :
            phase_ == Phase::ShortBreak ? config.short_s : config.long_s;
        return (uint64_t)s * 1000000;
    }
    State state_ = State::Idle;
    Phase phase_ = Phase::Countdown;
    uint64_t left_ = 300000000, deadline_ = 0, total_ = 300000000;
    uint32_t completed_ = 0;
};
}  // namespace desk
