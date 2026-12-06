// st_model.cpp -- see st_model.h. Pure logic, host-testable.
#include "st_model.h"

namespace st {

static bool is_final(Status s) {
    return s == Status::Pass || s == Status::Warn || s == Status::Fail || s == Status::Info;
}

void init(Model &m, bool animate) {
    m = Model{};
    m.animate = animate;
    m.page = Page::Scan;
    m.running = -1;
    for (int i = 0; i < kSlots; i++) m.status[i] = Status::Pending;
    m.dirty = true;
}

void scan_begin(Model &m, uint32_t now_ms) {
    (void)now_ms;
    const bool animate = m.animate;
    init(m, animate);
}

void test_started(Model &m, int slot, uint32_t now_ms) {
    if (slot < 0 || slot >= kSlots) return;
    m.status[slot] = Status::Running;
    m.running = (int8_t)slot;
    m.running_since_ms = now_ms;
    m.dirty = true;
}

void test_finished(Model &m, int slot, Status s, uint32_t now_ms) {
    if (slot < 0 || slot >= kSlots) return;
    m.status[slot] = is_final(s) ? s : Status::Fail;  // a test must end in a final state
    if (m.running == slot) m.running = -1;
    m.dirty = true;
    if (completed(m) == kSlots && !m.scan_complete) {
        m.scan_complete = true;
        m.scan_complete_ms = now_ms;
    }
}

static void enqueue(Model &m, Event e) {
    if (m.q_len >= kQueueLen) return;  // full: drop, like lcd154's queue
    m.queue[(m.q_head + m.q_len) % kQueueLen] = e;
    m.q_len++;
}

static Event dequeue(Model &m) {
    if (m.q_len == 0) return Event::None;
    const Event e = m.queue[m.q_head];
    m.q_head = (uint8_t)((m.q_head + 1) % kQueueLen);
    m.q_len--;
    return e;
}

static void move_focus(Model &m, int dir, uint32_t now_ms) {
    m.anim_from = m.focus;
    m.focus = (uint8_t)((m.focus + kSlots + dir) % kSlots);
    m.anim_dir = (int8_t)dir;
    m.animating = m.animate;
    m.anim_start_ms = now_ms;
    m.dirty = true;
}

Action on_event(Model &m, Event e, uint32_t now_ms) {
    if (e == Event::None) return Action::None;
    switch (m.page) {
        case Page::Scan:
            return Action::None;  // keys are ignored while tests run
        case Page::Overview:
            if (m.animating) {
                enqueue(m, e);
                return Action::None;
            }
            switch (e) {
                case Event::Next: move_focus(m, +1, now_ms); return Action::None;
                case Event::Prev: move_focus(m, -1, now_ms); return Action::None;
                case Event::Enter:
                    m.page = Page::Detail;
                    m.dirty = true;
                    return Action::CardOpened;
                case Event::Back: return Action::RerunAll;
                default: return Action::None;
            }
        case Page::Detail:
            switch (e) {
                case Event::Next:
                    m.focus = (uint8_t)((m.focus + 1) % kSlots);
                    m.dirty = true;
                    return Action::CardOpened;
                case Event::Prev:
                    m.focus = (uint8_t)((m.focus + kSlots - 1) % kSlots);
                    m.dirty = true;
                    return Action::CardOpened;
                case Event::Enter: m.dirty = true; return Action::CardAction;
                case Event::Back:
                    m.page = Page::Overview;
                    m.dirty = true;
                    return Action::CardClosed;
                default: return Action::None;
            }
    }
    return Action::None;
}

Action open_card(Model &m, int slot) {
    if (m.page == Page::Scan || slot < 0 || slot >= kSlots) return Action::None;
    m.animating = false;
    m.q_len = 0;
    m.focus = (uint8_t)slot;
    m.page = Page::Detail;
    m.dirty = true;
    return Action::CardOpened;
}

Action to_overview(Model &m) {
    if (m.page != Page::Detail) return Action::None;
    m.page = Page::Overview;
    m.dirty = true;
    return Action::CardClosed;
}

// Elapsed time as a signed value: a caller's `now` taken before a blocking
// call can be older than a timestamp set during it, and an unsigned
// difference would wrap to ~49 days (bug found in the P1 review: a rerun
// skipped the 600 ms hold). Negative means "not yet".
static int32_t since(uint32_t now_ms, uint32_t then_ms) { return (int32_t)(now_ms - then_ms); }

Action tick(Model &m, uint32_t now_ms) {
    if (m.page == Page::Scan && m.scan_complete && since(now_ms, m.scan_complete_ms) >= (int32_t)kScanHoldMs) {
        m.page = Page::Overview;
        m.focus = (uint8_t)first_problem(m);
        m.dirty = true;
        return Action::OverviewShown;
    }
    if (m.animating && since(now_ms, m.anim_start_ms) >= (int32_t)kAnimMs) {
        m.animating = false;
        m.dirty = true;
    }
    if (!m.animating && m.q_len > 0) {
        return on_event(m, dequeue(m), now_ms);
    }
    return Action::None;
}

uint16_t ease_out_cubic_q8(uint16_t p) {
    if (p >= 256) return 256;
    const uint32_t inv = 256u - p;
    const uint32_t inv3 = (inv * inv * inv) >> 16;  // (1-p)^3 in q8
    return (uint16_t)(256u - inv3);
}

uint16_t eased_q8(const Model &m, uint32_t now_ms) {
    if (!m.animating) return 256;
    const int32_t dt = since(now_ms, m.anim_start_ms);
    if (dt <= 0) return 0;
    if (dt >= (int32_t)kAnimMs) return 256;
    return ease_out_cubic_q8((uint16_t)((uint32_t)dt * 256u / kAnimMs));
}

int32_t focus_angle_x10(const Model &m, uint32_t now_ms) {
    const int32_t slot_x10 = 3600 / kSlots;
    int32_t a;
    if (m.animating) {
        a = m.anim_from * slot_x10 + m.anim_dir * slot_x10 * (int32_t)eased_q8(m, now_ms) / 256;
    } else {
        a = m.focus * slot_x10;
    }
    a %= 3600;
    if (a < 0) a += 3600;
    return a;
}

int first_problem(const Model &m) {
    for (int i = 0; i < kSlots; i++) {
        if (m.status[i] == Status::Warn || m.status[i] == Status::Fail) return i;
    }
    return 0;
}

int count(const Model &m, Status s) {
    int n = 0;
    for (int i = 0; i < kSlots; i++) n += (m.status[i] == s);
    return n;
}

int completed(const Model &m) {
    int n = 0;
    for (int i = 0; i < kSlots; i++) n += is_final(m.status[i]);
    return n;
}

bool settled(const Model &m) { return !m.animating && m.q_len == 0; }

}  // namespace st
