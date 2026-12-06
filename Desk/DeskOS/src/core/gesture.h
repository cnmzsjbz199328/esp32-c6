// Click / long-press classification for one key, from debounced edges with
// timestamps. Pure logic (host-tested).
//
//  - DOWN / UP are reported for every edge.
//  - CLICK is reported on release only if the key was held < click_max_ms and
//    no LONG fired. So a long press never produces a click first (this fixes
//    the original game's "B long press pauses, then exits").
//  - LONG fires once while held, when held >= long_ms (checked by poll()).
#pragma once

#include <stdint.h>

namespace desk {

class Gesture {
public:
    enum : uint8_t { DOWN = 1, UP = 2, CLICK = 4, LONG = 8 };

    uint8_t onDown(uint32_t t) {
        if (held_) return 0;
        held_ = true;
        long_fired_ = false;
        down_at_ = t;
        return DOWN;
    }

    uint8_t onUp(uint32_t t, uint32_t click_max_ms) {
        if (!held_) return 0;
        held_ = false;
        uint8_t ev = UP;
        if (!long_fired_ && (int32_t)(t - down_at_) < (int32_t)click_max_ms) ev |= CLICK;
        return ev;
    }

    uint8_t poll(uint32_t now, uint32_t long_ms) {
        if (held_ && !long_fired_ && (int32_t)(now - down_at_) >= (int32_t)long_ms) {
            long_fired_ = true;
            return LONG;
        }
        return 0;
    }

    // Forget a press in progress (e.g. the screen changed under the finger):
    // no CLICK/LONG will follow until the key is released and pressed again.
    void swallow() {
        if (held_) long_fired_ = true;
    }

    bool held() const { return held_; }
    bool longFired() const { return long_fired_; }
    uint32_t heldFor(uint32_t now) const { return held_ ? now - down_at_ : 0; }

private:
    bool held_ = false;
    bool long_fired_ = false;
    uint32_t down_at_ = 0;
};

}  // namespace desk
