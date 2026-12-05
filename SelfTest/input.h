// input.h -- button debounce and click / long-press detection (pure logic).
//
// The state machine follows Waveshare-wulu/desk-buddy's ButtonLogic: the
// press time is taken from the raw edge, not from when the poll noticed it,
// and a long press is judged on how long the button was actually held. So a
// poll delayed by a blocking test (SD retries, the LED sweep) still reports
// the right gesture. Timings are this project's: 30 ms debounce, 600 ms long
// press (docs/02_UI_REDESIGN_PLAN.md section 5.2).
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
