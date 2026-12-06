// st_model.h -- pure UI state for the SelfTest graphical UI.
//
// No Arduino or hardware headers: only <stdint.h>, and time comes in as
// now_ms from the caller, so the same file builds on the host for
// test/st_model_test.cpp (layering borrowed from esp32-amoled and
// Waveshare-wulu/desk-buddy's desk_buddy_core). See docs/02_UI_REDESIGN_PLAN.md
// sections 5 (pages, keys) and 7 (code layout).
#pragma once
#include <stdint.h>

namespace st {

constexpr int kSlots = 8;             // 8 tests = 8 ring segments = 8 LEDs
constexpr uint32_t kAnimMs = 220;     // focus move, ease-out cubic
constexpr uint32_t kScanHoldMs = 600; // pause on the finished scan before Overview
constexpr int kQueueLen = 8;          // events queued while an animation runs

enum class Status : uint8_t { Pending, Running, Pass, Warn, Fail, Info };
enum class Page : uint8_t { Scan, Overview, Detail };
// Semantic events. Local buttons and serial input map onto the same four, so
// a future remote (BLE) input reuses this path unchanged.
enum class Event : uint8_t { None, Next, Prev, Enter, Back };
// What the app layer must do after an event or tick.
enum class Action : uint8_t {
    None,
    RerunAll,      // Overview + Back: run every test again
    CardAction,    // Detail + Enter: the card's own action
    CardOpened,    // entered Detail or switched card: reset per-card state
    CardClosed,    // left Detail for Overview
    OverviewShown, // Scan finished and the hold expired
};

struct Model {
    Page page;
    Status status[kSlots];
    int8_t running;            // slot under test during Scan, -1 when none
    uint32_t running_since_ms;
    bool scan_complete;
    uint32_t scan_complete_ms;
    uint8_t focus;             // Overview focus slot, or the open Detail card
    bool animate;              // false when there is no canvas: moves are instant
    bool animating;
    uint8_t anim_from;
    int8_t anim_dir;           // +1 clockwise, -1 counter-clockwise
    uint32_t anim_start_ms;
    Event queue[kQueueLen];
    uint8_t q_head;
    uint8_t q_len;
    bool dirty;                // something changed; the app clears it after drawing
};

void init(Model &m, bool animate);
void scan_begin(Model &m, uint32_t now_ms);
void test_started(Model &m, int slot, uint32_t now_ms);
void test_finished(Model &m, int slot, Status s, uint32_t now_ms);

Action on_event(Model &m, Event e, uint32_t now_ms);
// Direct navigation for scripted checks (serial '0'..'7' and 'o'); ignored
// during Scan. open_card -> CardOpened; to_overview -> CardClosed when it
// left a card, None when already on Overview (unlike Back, never reruns).
Action open_card(Model &m, int slot);
Action to_overview(Model &m);
// Advances time: Scan -> Overview after the hold, ends animations and
// replays one queued event per finished animation.
Action tick(Model &m, uint32_t now_ms);

// 0..256 progress of the running focus animation after easing (256 = done).
uint16_t eased_q8(const Model &m, uint32_t now_ms);
uint16_t ease_out_cubic_q8(uint16_t linear_q8);
// Focus position in tenths of a degree, 0 = 12 o'clock, clockwise; follows
// the animation, so the renderer can slide the highlight between slots.
int32_t focus_angle_x10(const Model &m, uint32_t now_ms);

// Overview opens on the first WARN or FAIL slot; INFO is neutral (battery is
// always INFO), and with no problem the focus starts at slot 0.
int first_problem(const Model &m);
int count(const Model &m, Status s);
int completed(const Model &m);  // slots with a final status
bool settled(const Model &m);   // not animating and nothing queued

}  // namespace st
