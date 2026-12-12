#include "coop_config.h"

#include "coop_wire.h"

namespace coop {

const GameCfg &config() {
    static const GameCfg cfg;
    return cfg;
}

uint32_t configHash() {
    const GameCfg &c = config();
    uint8_t buf[320];
    Writer w(buf, sizeof(buf));
    w.u16(kConfigVersion);
    w.u32(kTickMs);
    const RelayCfg &r = c.relay;
    w.u16(r.flight_ms), w.u16(r.normal_ms), w.u16(r.perfect_ms), w.u16(r.spam_ms);
    w.u16(r.lead_ms), w.u16(r.late_ms), w.u8(r.cells);
    for (int s = 0; s < kSegments; ++s) w.u8(r.target[s]), w.u16(r.rest_ms[s]), w.u8(r.swap_first[s]);
    const BridgeCfg &b = c.bridge;
    w.u16(b.deploy_ms), w.u16(b.open_ms), w.u16(b.cool_ms), w.u16(b.lead_ms);
    w.u16(b.speed_cpx), w.u16(b.jump_ticks), w.u16(b.jump_h_cpx), w.u16(b.retry_back_px), w.u16(b.max_lag_ticks);
    for (int s = 0; s < kSegments; ++s) {
        w.i16(b.seg[s].length), w.u8(b.seg[s].runner_swap), w.u8(b.seg[s].ngaps);
        for (int g = 0; g < b.seg[s].ngaps; ++g) w.i16(b.seg[s].gaps[g].x), w.i16(b.seg[s].gaps[g].w), w.u8(b.seg[s].gaps[g].kind);
    }
    using namespace timing;
    const uint32_t t[] = {kHeartbeatMs, kPlayPingMs, kSyncPingMs, kStatePlayMs, kStateIdleMs, kLinkLostMs, kGiveUpMs,
                          kRetransmitMs, kDiscoverPeriodMs, kDiscoverTimeoutMs, kPeerExpireMs, kInviteRetryMs,
                          kInviteTimeoutMs, kInvitedTimeoutMs, kCountStartMs, kCountResumeMs, kCountRetryMs,
                          kCountNextMs, kCountSyncMs, kRunEndMissMs, kRunEndClearMs, kRunEndLevelMs, kLevelClearShowMs,
                          kMaxCatchupTicks, kBridgeLateTicks, kBridgeMinLeadTicks, kMaxInputAgeTicks, kCommitLateMs,
                          kMaxRttMs};
    for (uint32_t v : t) w.u32(v);
    return w.ok() ? fnv1a(buf, w.size()) : 0;
}

}  // namespace coop
