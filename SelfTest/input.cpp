// input.cpp -- see input.h. Pure logic, host-testable.
#include "input.h"

namespace input {

void ButtonLogic::init(bool pressed, uint32_t now_ms) {
    raw_ = pressed;
    stable_ = pressed;
    long_reported_ = pressed;  // held at boot: swallow this press
    raw_changed_ms_ = now_ms;
    pressed_at_ms_ = now_ms;
}

Gesture ButtonLogic::update(bool pressed, uint32_t now_ms) {
    if (pressed != raw_) {
        raw_ = pressed;
        raw_changed_ms_ = now_ms;
    }
    const bool transition = raw_ != stable_ && now_ms - raw_changed_ms_ >= kDebounceMs;
    if (transition && raw_) {
        stable_ = true;
        pressed_at_ms_ = raw_changed_ms_;
        long_reported_ = false;
    }
    if (!stable_) return Gesture::None;

    // While held, measure up to now; once released, up to the release edge.
    const uint32_t held_until_ms = raw_ ? now_ms : raw_changed_ms_;
    Gesture g = Gesture::None;
    if (!long_reported_ && held_until_ms - pressed_at_ms_ >= kLongPressMs) {
        long_reported_ = true;
        g = Gesture::Long;
    }
    if (transition && !raw_) {
        stable_ = false;
        if (!long_reported_) return Gesture::Click;
    }
    return g;
}

st::Event to_event(Key key, Gesture g) {
    if (g == Gesture::None) return st::Event::None;
    if (key == Key::Boot) return g == Gesture::Click ? st::Event::Next : st::Event::Prev;
    return g == Gesture::Click ? st::Event::Enter : st::Event::Back;
}

}  // namespace input
