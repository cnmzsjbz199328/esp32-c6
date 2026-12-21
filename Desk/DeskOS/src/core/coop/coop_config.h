// Star Relay shared game parameters (config version 4). Both devices must have
// the same values: the handshake compares kConfigVersion and configHash().
// Initial values from Desk/docs/40 §3; they still need hands-on tuning, and
// any change here bumps kConfigVersion and means rebuilding both firmwares.
#pragma once

#include <stdint.h>

namespace coop {

// 3: host-authoritative two-level journey, confirmed at each lobby.
// 4: chapter 1 "THE SPLIT" (prologue + sections 1-2) is the journey; RELAY/BRIDGE stay for diagnostics.
constexpr uint16_t kConfigVersion = 4;
constexpr uint32_t kTickMs = 10;  // fixed logic step

// Session timing. Both devices must use the same values, so configHash()
// covers them and the handshake refuses a mismatch. (The input margin is not
// here: each device protects its own key presses, see Session::setInputDelayMs.)
namespace timing {
constexpr uint32_t kHeartbeatMs = 500, kPlayPingMs = 100, kSyncPingMs = 100;
constexpr uint32_t kStatePlayMs = 250, kStateIdleMs = 500;
constexpr uint32_t kLinkLostMs = 2000, kGiveUpMs = 5000, kRetransmitMs = 120;
constexpr uint32_t kDiscoverPeriodMs = 1000, kDiscoverTimeoutMs = 60000, kPeerExpireMs = 4000;
constexpr uint32_t kInviteRetryMs = 300, kInviteTimeoutMs = 12000, kInvitedTimeoutMs = 15000;
constexpr uint32_t kCountStartMs = 3000, kCountResumeMs = 3000, kCountRetryMs = 1000, kCountNextMs = 1500,
                   kCountSyncMs = 2000;
constexpr uint32_t kRunEndMissMs = 800, kRunEndClearMs = 1200, kRunEndLevelMs = 1500, kLevelClearShowMs = 3000;
constexpr uint32_t kMaxCatchupTicks = 50, kBridgeLateTicks = 10, kBridgeMinLeadTicks = 3, kMaxInputAgeTicks = 40;
constexpr uint32_t kCommitLateMs = 300, kMaxRttMs = 1000;
constexpr uint32_t kDefaultInputDelayMs = 70;  // per device; default for a 25 ms debounce + 5 ms poll + one loop pass
}  // namespace timing

enum Level : uint8_t { LEVEL_RELAY = 0, LEVEL_BRIDGE = 1, LEVEL_SPLIT = 2, LEVEL_COUNT = 3 };
constexpr int kSegments = 3;  // per level (SPLIT: prologue, section 1, section 2)

// RELAY ("energy delivery"): catch the ball alternately; fill 8 cells.
struct RelayCfg {
    uint16_t flight_ms = 1500;   // throw -> arrival
    uint16_t normal_ms = 180;    // +- window around arrival
    uint16_t perfect_ms = 70;    // +- perfect window
    uint16_t spam_ms = 250;      // recovery after an extra press
    uint16_t lead_ms = 1500;     // run start -> first arrival
    uint16_t late_ms = 600;      // result may arrive this late before a sync pause
    uint8_t cells = 8;
    // per segment: tutorial single passes -> rally -> rally with the other player first
    uint8_t target[kSegments] = {2, 5, 8};
    uint16_t rest_ms[kSegments] = {1000, 0, 0};  // pause between balls
    uint8_t swap_first[kSegments] = {0, 0, 1};
};

// BRIDGE: one player runs (auto-run, A = jump), the other deploys a bridge.
enum GapKind : uint8_t { GAP_JUMP = 1, GAP_BRIDGE = 2 };
struct Gap {
    int16_t x, w;  // px from the segment start
    uint8_t kind;
};
constexpr int kMaxGaps = 4;
struct BridgeSeg {
    int16_t length;        // px; reaching it clears the segment
    uint8_t runner_swap;   // 0: the run's "first" player runs, 1: the other one
    uint8_t ngaps;
    Gap gaps[kMaxGaps];
};
struct BridgeCfg {
    uint16_t deploy_ms = 300, open_ms = 1800, cool_ms = 600;
    uint16_t lead_ms = 120;          // press -> bridge starts deploying (preview time)
    uint16_t speed_cpx = 48;         // runner speed, 1/100 px per tick (48 px/s)
    uint16_t jump_ticks = 60;        // fixed jump: 600 ms, 28.8 px
    uint16_t jump_h_cpx = 2200;      // 22 px apex
    uint16_t retry_back_px = 70;     // restart this far before the failed obstacle
    uint16_t max_lag_ticks = 50;     // unconfirmed runner input older than this -> sync pause
    BridgeSeg seg[kSegments] = {
        // wide-window single bridge
        {400, 0, 2, {{120, 12, GAP_JUMP}, {250, 48, GAP_BRIDGE}}},
        // two bridges in a row
        {500, 0, 3, {{100, 12, GAP_JUMP}, {190, 48, GAP_BRIDGE}, {380, 48, GAP_BRIDGE}}},
        // roles swapped
        {500, 1, 4, {{90, 12, GAP_JUMP}, {170, 48, GAP_BRIDGE}, {290, 12, GAP_JUMP}, {380, 48, GAP_BRIDGE}}},
    };
};

// SPLIT (chapter 1, design: S3 repo docs/15_CHAPTER1_DESIGN.md): holding A makes light panels
// exist in the PARTNER's world: a bridge over each gap, a wall at each wall post. Each runner
// walks on its own towards the seam between the boards; nobody steers their own runner.
enum SplitKind : uint8_t { SK_GAP = 1, SK_WALL = 2, SK_FLAG = 3, SK_SYNC = 4, SK_LAMP = 5 };
struct SplitThing {
    int16_t x, w;   // px from the section start; w: gap width
    uint8_t kind;   // SplitKind
    uint8_t arg;    // SK_GAP: 1 = the runner waits at the edge until there is a bridge (teaching)
};
constexpr int kMaxThings = 20;
struct SplitSide {
    uint8_t n;
    SplitThing t[kMaxThings];  // ordered by x
};
struct SplitSec {
    int16_t length;       // px; a runner that reaches it waits there; both there clears the section
    SplitSide side[2];    // [slot]: 0 NOVA, 1 ECHO (the same direction in world x; ECHO is drawn mirrored)
};
struct SplitCfg {
    uint16_t speed_cpx = 32;       // 1/100 px per tick (32 px/s)
    uint8_t body_px = 5;           // half width of a runner
    uint8_t grace_ticks = 35;      // a bridge outlives the release by 350 ms; a wall vanishes at once
    uint8_t lead_ticks = 12;       // a key edge takes effect this long after it happened, on both boards
    uint8_t idle_falls = 3;        // falls without a partner key edge: the runner waits at its flag
    uint8_t lamp_ticks = 30;       // prologue: a lamp lit this long stays lit
    uint16_t respawn_ticks = 150;  // a fall -> walking again from the last flag
    uint16_t max_lag_ticks = 50;   // unconfirmed ticks before a resync
    SplitSec sec[kSegments] = {
        // prologue: one corridor across both screens; my key lights the lamp on the partner's screen
        {88, {{1, {{64, 0, SK_LAMP, 0}}}, {1, {{64, 0, SK_LAMP, 0}}}}},
        // 1 HOLD: the runner waits at each gap until the partner holds; a door for both; then both at once
        {290,
         {{6, {{10, 0, SK_FLAG, 0}, {70, 28, SK_GAP, 1}, {110, 0, SK_FLAG, 0}, {180, 0, SK_SYNC, 0},
               {186, 0, SK_FLAG, 0}, {220, 40, SK_GAP, 1}}},
          {5, {{10, 0, SK_FLAG, 0}, {130, 28, SK_GAP, 1}, {180, 0, SK_SYNC, 0}, {186, 0, SK_FLAG, 0},
               {220, 40, SK_GAP, 1}}}}},
        // 2 LET GO: walls and gaps alternate, the two runners out of step
        {640,
         {{16, {{10, 0, SK_FLAG, 0}, {70, 0, SK_WALL, 0}, {124, 32, SK_GAP, 0}, {164, 0, SK_FLAG, 0},
                {186, 0, SK_WALL, 0}, {240, 40, SK_GAP, 0}, {288, 0, SK_FLAG, 0}, {310, 0, SK_WALL, 0},
                {364, 32, SK_GAP, 0}, {403, 0, SK_FLAG, 0}, {420, 24, SK_GAP, 0}, {452, 0, SK_FLAG, 0},
                {474, 0, SK_WALL, 0}, {528, 32, SK_GAP, 0}, {568, 0, SK_FLAG, 0}, {590, 0, SK_WALL, 0}}},
          {16, {{10, 0, SK_FLAG, 0}, {70, 32, SK_GAP, 0}, {110, 0, SK_FLAG, 0}, {132, 0, SK_WALL, 0},
                {186, 32, SK_GAP, 0}, {226, 0, SK_FLAG, 0}, {248, 0, SK_WALL, 0}, {302, 40, SK_GAP, 0},
                {349, 0, SK_FLAG, 0}, {366, 24, SK_GAP, 0}, {398, 0, SK_FLAG, 0}, {420, 0, SK_WALL, 0},
                {474, 32, SK_GAP, 0}, {514, 0, SK_FLAG, 0}, {536, 0, SK_WALL, 0}, {590, 32, SK_GAP, 0}}}}},
    };
};

struct GameCfg {
    RelayCfg relay;
    BridgeCfg bridge;
    SplitCfg split;
};

const GameCfg &config();
// FNV-1a over the explicit little-endian encoding of every field above.
uint32_t configHash();

}  // namespace coop
