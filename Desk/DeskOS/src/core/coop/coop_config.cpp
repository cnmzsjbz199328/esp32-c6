#include "coop_config.h"

#include "coop_wire.h"

namespace coop {

const GameCfg &config() {
    static const GameCfg cfg;
    return cfg;
}

uint32_t configHash() {
    const GameCfg &c = config();
    uint8_t buf[1024];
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
    const SplitCfg &sp = c.split;
    w.u16(sp.speed_cpx), w.u8(sp.body_px), w.u8(sp.grace_ticks), w.u8(sp.lead_ticks), w.u8(sp.idle_falls);
    w.u8(sp.lamp_ticks), w.u16(sp.respawn_ticks), w.u16(sp.max_lag_ticks);
    for (int s = 0; s < kSegments; ++s) {
        w.i16(sp.sec[s].length);
        for (int p = 0; p < 2; ++p) {
            const SplitSide &d = sp.sec[s].side[p];
            w.u8(d.n);
            for (int i = 0; i < d.n && i < kMaxThings; ++i) w.i16(d.t[i].x), w.i16(d.t[i].w), w.u8(d.t[i].kind), w.u8(d.t[i].arg);
        }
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
