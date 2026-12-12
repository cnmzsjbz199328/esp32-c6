// Star Relay game rules: RELAY catch judging and the BRIDGE fixed-step runner.
// Deterministic integer logic only (same result on every device). Times are
// "run ms" or ticks (kTickMs) since the start of the current run.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "coop_config.h"

namespace coop {

enum Result : uint8_t { RES_MISS = 0, RES_NORMAL = 1, RES_PERFECT = 2 };
enum class Outcome : uint8_t { None = 0, Miss = 1, SegClear = 2, LevelClear = 3, Fall = 4 };
const char *outcomeName(Outcome o);

// ---------------------------------------------------------------- RELAY

namespace relay {
int32_t arrival(int seg, uint32_t ball);           // run ms the ball reaches its catcher
uint8_t segFirst(int seg, uint8_t first);          // slot that catches ball 0 of the segment
uint8_t catcher(int seg, uint8_t first, uint32_t ball);
}  // namespace relay

// Judges one player's own catches from local key-down times (run ms).
// Rules: one new down per ball; holding does not catch; a down outside the
// player's window starts a spam_ms recovery (also restarted by downs during
// it); a press before the window never turns into a later hit. Ball k is only
// judged once ball k-1 (the partner's) is known to be resolved.
class RelayJudge {
public:
    void reset(int seg, uint8_t first, uint8_t me);
    struct Verdict {
        uint16_t ball;
        uint8_t result;   // Result
        int16_t dt;       // press - arrival, ms
    };
    // resolved = number of balls already committed (balls < resolved are done).
    bool down(int32_t t, uint32_t resolved, Verdict *v);
    bool expire(int32_t t, uint32_t resolved, Verdict *v);  // window passed without a catch
    uint32_t nextBall() const { return next_; }
    bool locked(int32_t t) const { return t < lock_until_; }
    int32_t lockUntil() const { return lock_until_; }
    uint32_t spamCount() const { return spam_; }

private:
    int seg_ = 0;
    uint8_t first_ = 0, me_ = 0;
    uint32_t next_ = 0;  // my next ball
    int32_t lock_until_ = -0x40000000;
    uint32_t spam_ = 0;
};

// ---------------------------------------------------------------- BRIDGE

enum BridgePhase : uint8_t { BR_IDLE = 0, BR_DEPLOY = 1, BR_OPEN = 2, BR_COOL = 3 };

struct BridgeState {
    uint32_t tick = 0;   // ticks simulated so far (state at the start of this tick)
    int32_t x = 0;       // runner centre, 1/100 px from the segment start
    int16_t jump = -1;   // ticks since take-off, -1 on the ground
    uint8_t bphase = BR_IDLE;
    int16_t bticks = 0;  // ticks spent in bphase
    int8_t bgap = -1;    // gap covered by the bridge
    uint8_t fell = 0, done = 0;
    int8_t fell_gap = -1;
    uint32_t end_tick = 0;  // tick of the fall / finish
};
int32_t bridgeY(const BridgeState &s);  // jump height, 1/100 px
uint32_t bridgeHash(const BridgeState &s);
uint8_t bridgeRunner(int seg, uint8_t first);
// Where a retry / resume starts (1/100 px): before the obstacle that was failed
// or not yet passed, never before the segment start.
int32_t bridgeRestartX(int seg, int32_t x_cpx, int fell_gap);
// One fixed step with the inputs that take effect at s.tick.
void bridgeStep(int seg, BridgeState &s, bool jump, bool bridge);

class BridgeRun {
public:
    static constexpr int kHistory = 64;
    static constexpr int kMaxJumps = 128, kMaxBridges = 16;  // presses are >= 100 ms apart: <= ~105 per segment
    void reset(int seg, int32_t start_x);
    // Simulates up to `tick` (cur().tick == tick afterwards), at most max_steps.
    // Returns false if it had to stop early.
    bool advanceTo(uint32_t tick, uint32_t max_steps = 0xffffffff);
    // Inputs; false = older than the history (caller must resynchronise) or full.
    bool addJump(uint32_t tick);
    bool addBridge(uint32_t tick);
    bool hasJump(uint32_t tick) const;
    const BridgeState &cur() const { return cur_; }
    bool stateAt(uint32_t tick, BridgeState *out) const;
    int seg() const { return seg_; }
    int jumps() const { return njumps_; }
    int bridges() const { return nbridges_; }
    uint32_t bridgeTick(int i) const { return bridges_[i]; }
    uint32_t rewinds() const { return rewinds_; }

private:
    bool insert(uint32_t *arr, int *n, int cap, uint32_t tick);
    bool rewindTo(uint32_t tick);
    bool contains(const uint32_t *arr, int n, uint32_t tick) const;
    int seg_ = 0;
    BridgeState cur_;
    BridgeState hist_[kHistory];
    uint32_t jumps_[kMaxJumps];
    uint32_t bridges_[kMaxBridges];
    int njumps_ = 0, nbridges_ = 0;
    uint32_t rewinds_ = 0;
};

}  // namespace coop
