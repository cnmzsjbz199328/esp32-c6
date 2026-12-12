// Star Relay shared game parameters (config version 3). Both devices must have
// the same values: the handshake compares kConfigVersion and configHash().
// Initial values from Desk/docs/40 §3; they still need hands-on tuning, and
// any change here bumps kConfigVersion and means rebuilding both firmwares.
#pragma once

#include <stdint.h>

namespace coop {

constexpr uint16_t kConfigVersion = 3;  // 3: host-authoritative two-level journey, confirmed at each lobby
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

enum Level : uint8_t { LEVEL_RELAY = 0, LEVEL_BRIDGE = 1, LEVEL_COUNT = 2 };
constexpr int kSegments = 3;  // per level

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

struct GameCfg {
    RelayCfg relay;
    BridgeCfg bridge;
};

const GameCfg &config();
// FNV-1a over the explicit little-endian encoding of every field above.
uint32_t configHash();

}  // namespace coop
