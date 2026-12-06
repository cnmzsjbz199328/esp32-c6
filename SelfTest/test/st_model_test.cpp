// st_model_test.cpp -- host tests for the pure UI logic (st_model + input).
// arduino-cli never compiles this folder. Run:
//   bash SelfTest/test/run_host_tests.sh
// CHECK style borrowed from Waveshare-wulu/desk-buddy tests/test_desk_buddy_core.cpp.
#include <cstdio>

#include "../input.h"
#include "../st_model.h"

static int g_run = 0, g_failed = 0;

#define CHECK(cond, msg)                                                            \
    do {                                                                            \
        ++g_run;                                                                    \
        if (!(cond)) {                                                              \
            ++g_failed;                                                             \
            std::fprintf(stderr, "[FAIL] %s:%d - %s\n", __func__, __LINE__, msg);   \
        }                                                                           \
    } while (0)

using st::Action;
using st::Event;
using st::Page;
using st::Status;

// Run a full scan with the given results and let the hold expire.
static void finish_scan(st::Model &m, const Status (&res)[8], uint32_t &now) {
    st::scan_begin(m, now);
    for (int i = 0; i < 8; i++) {
        st::test_started(m, i, now);
        now += 10;
        st::test_finished(m, i, res[i], now);
    }
    now += st::kScanHoldMs;
    st::tick(m, now);
}

// Advance time until the model has no animation and nothing queued.
static void settle(st::Model &m, uint32_t &now) {
    for (int i = 0; i < 100 && !st::settled(m); i++) {
        now += 33;
        st::tick(m, now);
    }
}

static const Status kAllPass[8] = {Status::Pass, Status::Pass, Status::Pass, Status::Pass,
                                   Status::Pass, Status::Pass, Status::Pass, Status::Pass};
static const Status kBench[8] = {Status::Info, Status::Pass, Status::Pass, Status::Pass,
                                 Status::Warn, Status::Pass, Status::Info, Status::Info};

static void test_scan_flow() {
    st::Model m;
    st::init(m, true);
    uint32_t now = 1000;
    CHECK(m.page == Page::Scan, "starts on Scan");
    st::scan_begin(m, now);
    for (int i = 0; i < 8; i++) {
        CHECK(st::on_event(m, Event::Next, now) == Action::None, "keys ignored during Scan");
        st::test_started(m, i, now);
        CHECK(m.running == i && m.status[i] == Status::Running, "running slot tracked");
        st::test_finished(m, i, kBench[i], now + 5);
        CHECK(m.running == -1, "running cleared");
    }
    CHECK(m.scan_complete, "scan complete after 8 results");
    now += 5;
    CHECK(st::tick(m, now + st::kScanHoldMs - 1) == Action::None && m.page == Page::Scan,
          "still on Scan before the 600 ms hold ends");
    CHECK(st::tick(m, now + st::kScanHoldMs) == Action::OverviewShown, "Overview after hold");
    CHECK(m.page == Page::Overview, "page is Overview");
    CHECK(m.focus == 4, "focus on first WARN/FAIL (SD), not on INFO");
    CHECK(st::count(m, Status::Info) == 3 && st::count(m, Status::Warn) == 1, "counts");

    st::Model p;
    st::init(p, true);
    uint32_t t = 0;
    finish_scan(p, kAllPass, t);
    CHECK(p.focus == 0, "all pass -> focus slot 0");

    st::Model q;
    st::init(q, true);
    st::scan_begin(q, 0);
    st::test_finished(q, 3, Status::Running, 1);
    CHECK(q.status[3] == Status::Fail, "non-final result is recorded as FAIL");
}

static void test_focus_cycle_and_animation() {
    st::Model m;
    st::init(m, true);
    uint32_t now = 0;
    finish_scan(m, kAllPass, now);
    for (int i = 1; i <= 8; i++) {
        st::on_event(m, Event::Next, now);
        CHECK(m.animating, "Next starts an animation");
        CHECK(m.focus == i % 8, "focus moves clockwise");
        settle(m, now);
    }
    CHECK(m.focus == 0, "8 x Next wraps back to slot 0");
    st::on_event(m, Event::Prev, now);
    CHECK(m.focus == 7, "Prev from 0 wraps to 7");
    // Animation angle: starts at the old slot, ends on the new one.
    CHECK(st::focus_angle_x10(m, now) == 0, "angle starts at old slot (0 deg)");
    CHECK(st::focus_angle_x10(m, now + st::kAnimMs) == 3150, "angle ends at slot 7 (315 deg)");
    const int32_t mid = st::focus_angle_x10(m, now + st::kAnimMs / 2);
    CHECK(mid > 3150 && mid < 3600, "mid-animation angle between slot 0 and slot 7, going CCW");
    settle(m, now);
    CHECK(!m.animating, "animation ends");
}

static void test_queue() {
    st::Model m;
    st::init(m, true);
    uint32_t now = 0;
    finish_scan(m, kAllPass, now);
    st::on_event(m, Event::Next, now);      // starts the animation to slot 1
    st::on_event(m, Event::Next, now + 1);  // queued
    st::on_event(m, Event::Next, now + 2);  // queued
    st::on_event(m, Event::Prev, now + 3);  // queued
    CHECK(m.q_len == 3, "three events queued during the animation");
    CHECK(m.focus == 1, "queued events don't move focus yet");
    settle(m, now);
    CHECK(m.focus == 2, "1 + 1 + 1 - 1 = slot 2 after the queue drains");
    for (int i = 0; i < 20; i++) st::on_event(m, Event::Next, now);
    CHECK(m.q_len == st::kQueueLen, "queue is capped");
    settle(m, now);
    CHECK(m.focus == (2 + 1 + st::kQueueLen) % 8, "capped queue replays in order");

    st::on_event(m, Event::Next, now);
    st::on_event(m, Event::Enter, now + 1);  // queued Enter opens the card after the move
    settle(m, now);
    CHECK(m.page == Page::Detail, "queued Enter is replayed");
}

static void test_detail_flow() {
    st::Model m;
    st::init(m, true);
    uint32_t now = 0;
    finish_scan(m, kBench, now);  // focus 4 (SD)
    CHECK(st::on_event(m, Event::Enter, now) == Action::CardOpened, "Enter opens a card");
    CHECK(m.page == Page::Detail && m.focus == 4, "Detail on the focused slot");
    CHECK(st::on_event(m, Event::Next, now) == Action::CardOpened && m.focus == 5, "next card");
    CHECK(!m.animating, "card switch is not animated");
    CHECK(st::on_event(m, Event::Prev, now) == Action::CardOpened && m.focus == 4, "prev card");
    for (int i = 0; i < 8; i++) st::on_event(m, Event::Next, now);
    CHECK(m.focus == 4, "8 x Next wraps around the cards");
    CHECK(st::on_event(m, Event::Enter, now) == Action::CardAction, "Enter = card action");
    CHECK(m.page == Page::Detail, "card action stays on the card");
    CHECK(st::on_event(m, Event::Back, now) == Action::CardClosed, "Back closes the card");
    CHECK(m.page == Page::Overview && m.focus == 4, "back on Overview, focus on that slot");
    CHECK(st::on_event(m, Event::Back, now) == Action::RerunAll, "Back on Overview reruns");
}

// Gaps found in the P1 review.
static void test_review_gaps() {
    // A stale `now` (taken before a blocking rerun) must not skip the hold.
    st::Model m;
    st::init(m, true);
    st::scan_begin(m, 5000);
    for (int i = 0; i < 8; i++) {
        st::test_started(m, i, 5000);
        st::test_finished(m, i, Status::Pass, 11000);  // tests ended at t = 11 s
    }
    CHECK(st::tick(m, 4990) == Action::None && m.page == Page::Scan, "stale now before completion: still Scan");
    CHECK(st::tick(m, 11599) == Action::None, "hold not over at 599 ms");
    CHECK(st::tick(m, 11600) == Action::OverviewShown, "hold over at 600 ms");
    // A stale now must not end an animation early either.
    st::on_event(m, Event::Next, 20000);
    CHECK(st::tick(m, 19000) == Action::None && m.animating, "stale now keeps the animation");
    CHECK(st::eased_q8(m, 19000) == 0, "stale now: eased progress 0");

    // FAIL before WARN: focus goes to the first problem, whichever kind.
    const Status mix[8] = {Status::Pass, Status::Fail, Status::Pass, Status::Warn,
                           Status::Pass, Status::Pass, Status::Info, Status::Pass};
    st::Model f;
    st::init(f, true);
    uint32_t now = 0;
    finish_scan(f, mix, now);
    CHECK(f.focus == 1, "first problem is the FAIL at slot 1");

    // Mixed queue keeps its order, and a queued Back reruns after the move.
    st::Model q;
    st::init(q, true);
    now = 0;
    finish_scan(q, kAllPass, now);
    st::on_event(q, Event::Next, now);  // -> 1, animating
    st::on_event(q, Event::Prev, now);  // queued: -> 0
    st::on_event(q, Event::Prev, now);  // queued: -> 7
    st::on_event(q, Event::Next, now);  // queued: -> 0
    st::on_event(q, Event::Prev, now);  // queued: -> 7
    uint8_t seen[4];
    for (int i = 0; i < 4; i++) {
        now += st::kAnimMs;
        st::tick(q, now);
        seen[i] = q.focus;
    }
    CHECK(seen[0] == 0 && seen[1] == 7 && seen[2] == 0 && seen[3] == 7, "mixed queue replays in order");
    settle(q, now);
    st::on_event(q, Event::Next, now);
    st::on_event(q, Event::Back, now);  // queued during the animation
    Action a = Action::None;
    for (int i = 0; i < 20 && a == Action::None; i++) {
        now += 33;
        a = st::tick(q, now);
    }
    CHECK(a == Action::RerunAll, "queued Back replays as RerunAll after the move");
}

static void test_direct_navigation() {
    st::Model m;
    st::init(m, true);
    uint32_t now = 0;
    st::scan_begin(m, now);
    CHECK(st::open_card(m, 3) == Action::None && m.page == Page::Scan, "no jumps during Scan");
    finish_scan(m, kAllPass, now);
    CHECK(st::to_overview(m) == Action::None && m.page == Page::Overview, "to_overview on Overview is a no-op");
    st::on_event(m, Event::Next, now);  // animating
    CHECK(st::open_card(m, 6) == Action::CardOpened, "open_card works mid-animation");
    CHECK(m.page == Page::Detail && m.focus == 6 && !m.animating && m.q_len == 0, "lands on card 6, clean");
    CHECK(st::open_card(m, 8) == Action::None && st::open_card(m, -1) == Action::None, "bad slot ignored");
    CHECK(st::open_card(m, 2) == Action::CardOpened && m.focus == 2, "card to card");
    CHECK(st::to_overview(m) == Action::CardClosed && m.page == Page::Overview && m.focus == 2,
          "to_overview leaves the card, focus kept");
}

static void test_no_canvas_mode() {
    st::Model m;
    st::init(m, false);
    uint32_t now = 0;
    finish_scan(m, kAllPass, now);
    st::on_event(m, Event::Next, now);
    CHECK(!m.animating && m.focus == 1, "without a canvas, moves are instant");
    st::on_event(m, Event::Next, now);
    CHECK(m.focus == 2 && m.q_len == 0, "no queueing when nothing animates");
}

static void test_easing() {
    CHECK(st::ease_out_cubic_q8(0) == 0, "ease(0) = 0");
    CHECK(st::ease_out_cubic_q8(256) == 256, "ease(1) = 1");
    uint16_t prev = 0;
    bool mono = true;
    for (uint16_t p = 0; p <= 256; p++) {
        const uint16_t e = st::ease_out_cubic_q8(p);
        if (e < prev) mono = false;
        prev = e;
    }
    CHECK(mono, "ease is monotonic");
    CHECK(st::ease_out_cubic_q8(128) > 200, "ease-out: 87.5 % done at half time");
}

static void test_buttons() {
    using input::Gesture;
    input::ButtonLogic b;
    b.init(false, 0);
    CHECK(b.update(true, 100) == Gesture::None, "press edge: nothing yet");
    CHECK(b.update(true, 129) == Gesture::None, "still bouncing at 29 ms");
    CHECK(b.update(true, 130) == Gesture::None && b.pressed(), "stable press at 30 ms");
    CHECK(b.update(false, 300) == Gesture::None, "release edge");
    CHECK(b.update(false, 330) == Gesture::Click, "click after release debounce");

    // Bounce shorter than the debounce window: no event at all.
    CHECK(b.update(true, 1000) == Gesture::None, "glitch down");
    CHECK(b.update(false, 1010) == Gesture::None, "glitch up");
    CHECK(b.update(false, 1100) == Gesture::None && !b.pressed(), "glitch ignored");

    // Long press fires while held, once, and the release adds nothing.
    b.update(true, 2000);
    b.update(true, 2030);
    CHECK(b.update(true, 2599) == Gesture::None, "not long at 599 ms");
    CHECK(b.update(true, 2600) == Gesture::Long, "long at 600 ms while held");
    CHECK(b.update(true, 3000) == Gesture::None, "long reported once");
    b.update(false, 3100);
    CHECK(b.update(false, 3130) == Gesture::None, "no click after a long press");

    // Delayed polling: the press was confirmed, then a blocking test held the
    // loop. A 700 ms hold first seen at release still counts as long (judged
    // from the edge times), and the release adds no click.
    b.update(true, 5000);
    b.update(true, 5030);
    CHECK(b.update(false, 5700) == Gesture::Long, "late poll: long judged from edge times");
    CHECK(b.update(false, 5730) == Gesture::None, "no click after that long press");
    // Same, but only 300 ms held: a click, not a long press.
    b.update(true, 6000);
    b.update(true, 6030);
    CHECK(b.update(false, 6300) == Gesture::None, "late poll of a short hold: not long");
    CHECK(b.update(false, 6330) == Gesture::Click, "short hold is a click");
    // Known limitation (P1 review): times are poll times. A 300 ms press whose
    // release is only seen 1 s later (loop blocked) reads as a long press.
    b.update(true, 6500);
    b.update(true, 6530);
    CHECK(b.update(false, 7500) == Gesture::Long, "late-seen release stretches a short press (documented)");
    b.update(false, 7530);
    // A press and release that both fall between two polls cannot be told
    // apart from a glitch; it is dropped (inherent to debouncing by polling).
    b.update(true, 8000);
    CHECK(b.update(false, 8700) == Gesture::None && b.update(false, 8800) == Gesture::None,
          "press never seen twice is dropped");

    input::ButtonLogic held;
    held.init(true, 0);  // held at boot
    CHECK(held.update(true, 2000) == Gesture::None, "held-at-boot press is swallowed");
    held.update(false, 2100);
    CHECK(held.update(false, 2130) == Gesture::None, "and its release too");

    CHECK(input::to_event(input::Key::Boot, Gesture::Click) == Event::Next, "BOOT click = Next");
    CHECK(input::to_event(input::Key::Boot, Gesture::Long) == Event::Prev, "BOOT long = Prev");
    CHECK(input::to_event(input::Key::Plus, Gesture::Click) == Event::Enter, "PLUS click = Enter");
    CHECK(input::to_event(input::Key::Plus, Gesture::Long) == Event::Back, "PLUS long = Back");
}

int main() {
    test_scan_flow();
    test_focus_cycle_and_animation();
    test_queue();
    test_detail_flow();
    test_direct_navigation();
    test_review_gaps();
    test_no_canvas_mode();
    test_easing();
    test_buttons();
    std::printf("host tests: %d checks, %d failed\n", g_run, g_failed);
    return g_failed == 0 ? 0 : 1;
}
