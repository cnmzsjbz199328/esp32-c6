// Practice partner / test player for Star Relay. Drives one Session through
// its public input functions only (the same calls the keys make), with a
// seeded timing jitter. Used on the device for PRACTICE (marked as such, never
// recorded as a two-player result) and by the host tests for both players.
#pragma once

#include <stdint.h>

#include "coop_session.h"

namespace coop {

class Bot {
public:
    struct Skill {
        int16_t jitter_ms = 50;        // relay press spread around the arrival
        uint16_t miss_permille = 0;    // actions deliberately not pressed (relay balls, jumps, bridges)
        int16_t jump_jitter_px = 2;    // bridge runner take-off spread
        int16_t bridge_jitter_ticks = 15;
        uint16_t ready_delay_ms = 400; // lobby / pause readiness
        bool auto_lobby = true;        // false: the bot only readies after its partner did
        uint16_t deliver_delay_ms = 0;  // a press reaches the session this long after its edge (debounce + loop)
        uint16_t call_delay_ms = 400;   // SPLIT: partner's need -> this bot's key (a call-out and a reaction)
    };
    void begin(uint32_t seed, const Skill &skill);
    void tick(Session &s, uint32_t now);
    uint32_t presses() const { return presses_; }
    Skill &skill() { return sk_; }

private:
    uint32_t rnd();
    int32_t uniform(int32_t lo, int32_t hi);
    uint32_t rng_ = 1;
    Skill sk_;
    uint16_t plan_epoch_ = 0xffff;
    uint32_t plan_ball_ = 0xffffffff;
    int32_t plan_ms_ = 0;
    bool plan_skip_ = false, plan_done_ = false;
    uint32_t ready_seen_ = 0;
    bool ready_wait_ = false;
    uint16_t gap_epoch_ = 0xffff;
    uint8_t gap_done_ = 0;     // bit per gap index handled in this epoch
    int32_t gap_aim_[8] = {};
    uint32_t presses_ = 0;
    bool pend_ = false;          // a press waiting for delivery
    uint32_t pend_edge_ = 0;
    bool pend_up_ = false;       // SPLIT: the waiting edge is a release
    uint16_t split_epoch_ = 0xffff;
    bool split_want_ = false;
    uint32_t split_since_ = 0;
    void press(Session &s, uint32_t edge, uint32_t now);
    void deliver(Session &s, bool up, uint32_t edge, uint32_t now);
};

}  // namespace coop
