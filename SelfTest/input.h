// input.h -- button debounce and click / long-press detection (pure logic).
//
// The state machine follows Waveshare-wulu/desk-buddy's ButtonLogic: the
// press starts at the poll that first saw the level change (not when the
// debounce confirmed it), and a release seen late still ends the press at
// the poll that saw it. Limitation (corrected after the P1 review): times are
// those of the polls, not of the real edges, so if the loop blocks while a
// button is down (only the ~1 s SD retry does, and keys are ignored during
// Scan), a short press can be stretched into a long one. desk-buddy avoids
// this with a dedicated 20 ms polling task. Timings are this project's: 30 ms
// debounce, 600 ms long press (docs/02_UI_REDESIGN_PLAN.md section 5.2).
#pragma once
#include <stdint.h>

#include "st_model.h"

namespace input {

constexpr uint32_t kDebounceMs = 30;
constexpr uint32_t kLongPressMs = 600;

enum class Gesture : uint8_t { None, Click, Long };
enum class Key : uint8_t { Boot, Plus };

class ButtonLogic {
public:
    // Call once at start-up: a button already held at boot reports nothing
    // until it has been released.
    void init(bool pressed, uint32_t now_ms);
    Gesture update(bool pressed, uint32_t now_ms);
    bool pressed() const { return stable_; }

private:
    bool raw_ = false;
    bool stable_ = false;
    bool long_reported_ = false;
    uint32_t raw_changed_ms_ = 0;
    uint32_t pressed_at_ms_ = 0;
};

// BOOT click = Next, BOOT long = Prev, PLUS click = Enter, PLUS long = Back.
st::Event to_event(Key key, Gesture g);

}  // namespace input
