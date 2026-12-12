// SOURCES: DeskOS/src/core/coop/coop_game.cpp DeskOS/src/core/coop/coop_config.cpp DeskOS/src/core/coop/coop_wire.cpp
// Star Relay rules: RELAY catch windows (boundaries, one press per ball, spam
// recovery, no early auto-hit), BRIDGE fixed-step replays proving every
// segment solvable with a measured input window, rewind determinism, history
// and catch-up bounds, retry positions.
#include <stdio.h>

#include "../../DeskOS/src/core/coop/coop_game.h"
#include "test_util.h"

using namespace coop;

namespace {

void relayTests() {
    const RelayCfg &c = config().relay;
    CHECK_EQ(relay::arrival(0, 0), c.lead_ms);
    CHECK_EQ(relay::arrival(0, 1), c.lead_ms + c.flight_ms + c.rest_ms[0]);
    CHECK_EQ(relay::arrival(1, 3), c.lead_ms + 3 * c.flight_ms);
    CHECK_EQ(relay::segFirst(0, 0), 0);
    CHECK_EQ(relay::segFirst(2, 0), 1);  // segment 3 swaps who starts
    CHECK_EQ(relay::catcher(1, 0, 0), 0);
    CHECK_EQ(relay::catcher(1, 0, 1), 1);
    CHECK_EQ(relay::catcher(1, 1, 0), 1);

    RelayJudge::Verdict v;
    const int32_t a0 = relay::arrival(1, 0), a2 = relay::arrival(1, 2);
    struct Case {
        int32_t dt;
        bool caught;
        uint8_t result;
    } cases[] = {{-181, false, 0}, {-180, true, RES_NORMAL}, {-71, true, RES_NORMAL}, {-70, true, RES_PERFECT},
                 {0, true, RES_PERFECT},  {70, true, RES_PERFECT},  {71, true, RES_NORMAL},  {180, true, RES_NORMAL},
                 {181, false, 0}};
    for (const auto &k : cases) {
        RelayJudge j;
        j.reset(1, 0, 0);
        const bool got = j.down(a0 + k.dt, 0, &v);
        char msg[32];
        snprintf(msg, sizeof(msg), "dt=%d", (int)k.dt);
        CHECK_MSG(got == k.caught, msg);
        if (got) {
            CHECK_MSG(v.result == k.result, msg);
            CHECK_EQ(v.ball, 0);
            CHECK_EQ(v.dt, k.dt);
        }
    }
    {  // one new press per ball: the second press is a spam press, the next ball still works
        RelayJudge j;
        j.reset(1, 0, 0);
        CHECK(j.down(a0, 0, &v));
        CHECK(!j.down(a0 + 20, 1, &v));
        CHECK(j.locked(a0 + 200));
        CHECK(!j.locked(a0 + 20 + c.spam_ms));
        CHECK(j.down(a2, 2, &v) && v.ball == 2);
    }
    {  // early press: no auto-hit later, recovery 250 ms, presses during recovery restart it
        RelayJudge j;
        j.reset(1, 0, 0);
        CHECK(!j.down(a0 - 300, 0, &v));          // lock until a0-50
        CHECK(!j.down(a0 - 100, 0, &v));          // restarts: lock until a0+150
        CHECK(!j.down(a0 + 100, 0, &v));          // still locked -> until a0+350
        CHECK(!j.expire(a0 + 180, 0, &v));
        CHECK(j.expire(a0 + 181, 0, &v) && v.result == RES_MISS && v.ball == 0);
        CHECK_EQ(j.spamCount(), 3);
        RelayJudge k;
        k.reset(1, 0, 0);
        CHECK(!k.down(a0 - 300, 0, &v));
        CHECK(k.down(a0 - 40, 0, &v) && v.result == RES_PERFECT);  // recovery over before the window
    }
    {  // a ball is only judged once the partner's previous ball is resolved
        RelayJudge j;
        j.reset(1, 0, 0);
        CHECK(j.down(a0, 0, &v));
        CHECK(!j.down(a2, 1, &v));       // ball 1 not resolved yet
        CHECK(!j.expire(a2 + 500, 1, &v));
        RelayJudge k;
        k.reset(1, 0, 1);  // the second player: balls 1, 3, ...
        CHECK_EQ(k.nextBall(), 1);
        CHECK(k.down(relay::arrival(1, 1) + 10, 1, &v) && v.ball == 1);
    }
    {  // segment 3 swaps the first catcher
        RelayJudge j;
        j.reset(2, 0, 0);
        CHECK_EQ(j.nextBall(), 1);
    }
}

// Runs one segment from x=0 with scripted inputs; returns the final state.
BridgeState play(int seg, int jump_offset_px, int32_t bridge_lead_ticks, bool rewind_inputs = false) {
    const BridgeCfg &b = config().bridge;
    const BridgeSeg &S = b.seg[seg];
    BridgeRun r;
    r.reset(seg, 0);
    int done_mask = 0;
    for (uint32_t t = 0; t < 4000; ++t) {
        const BridgeState &c = r.cur();
        if (c.fell || c.done) break;
        for (int g = 0; g < S.ngaps; ++g) {
            if (done_mask & (1 << g)) continue;
            const Gap &gp = S.gaps[g];
            if (gp.kind == GAP_JUMP && c.jump < 0 && c.x >= (gp.x - 8 + jump_offset_px) * 100) {
                done_mask |= 1 << g;
                if (rewind_inputs && t >= 5) r.addJump(t - 5);  // the same press, delivered 50 ms late
                else r.addJump(t);
            }
            if (gp.kind == GAP_BRIDGE && (gp.x * 100 - c.x) / (int32_t)b.speed_cpx <= bridge_lead_ticks) {
                done_mask |= 1 << g;
                r.addBridge(t + b.lead_ms / kTickMs);
            }
        }
        r.advanceTo(t + 1);
    }
    return r.cur();
}

void bridgeTests() {
    const BridgeCfg &b = config().bridge;
    // Every segment is solvable with the bots' aim (8 px before jump gaps, bridge ~0.8 s ahead).
    for (int s = 0; s < kSegments; ++s) {
        const BridgeState e = play(s, 0, 82);
        char msg[32];
        snprintf(msg, sizeof(msg), "segment %d", s);
        CHECK_MSG(e.done == 1 && e.fell == 0, msg);
        const uint32_t ms = e.end_tick * kTickMs;
        printf("bridge segment %d: %u ms to finish\n", s, (unsigned)ms);
        CHECK(ms >= 7000 && ms <= 12000);
        // Late-delivered jumps (rewind) give the same outcome as on-time ones.
        const BridgeState l = play(s, 0, 82, true);
        CHECK_MSG(l.done == 1, msg);
        // Doing nothing fails.
        const BridgeState n = play(s, 1000, -1000);
        CHECK_MSG(n.fell == 1, msg);
    }
    // Measured windows: bridge lead (ticks before the runner reaches the gap) and jump offset (px).
    int blo = 999, bhi = -999;
    for (int lead = 0; lead <= 200; ++lead) {
        const BridgeState e = play(0, 0, lead);
        if (e.done) blo = lead < blo ? lead : blo, bhi = lead > bhi ? lead : bhi;
    }
    printf("bridge press window (segment 1): %d..%d ticks before the gap = %d ms\n", blo, bhi, (bhi - blo + 1) * 10);
    CHECK(bhi - blo + 1 >= 60);  // "wide window": at least 600 ms
    int jlo = 999, jhi = -999;
    for (int off = -20; off <= 20; ++off) {
        const BridgeState e = play(0, off, 82);
        if (e.done) jlo = off < jlo ? off : jlo, jhi = off > jhi ? off : jhi;
    }
    printf("jump window: %d..%d px around the aim (%d px = %d ms)\n", jlo, jhi, jhi - jlo + 1,
           (jhi - jlo + 1) * 100 * 10 / (int)b.speed_cpx);
    CHECK(jhi - jlo + 1 >= 12);
    // Pressing again does not extend: a second bridge request while open is ignored.
    {
        BridgeRun r;
        r.reset(0, 0);
        r.addBridge(10);
        r.addBridge(100);
        r.addJump(233);  // clear the jump gap at 120 px so the run keeps going
        r.advanceTo(240);
        CHECK(r.cur().bphase == BR_COOL);  // 10 + 30 deploy + 180 open = 220
        r.advanceTo(400);
        CHECK(r.cur().bphase == BR_IDLE);
    }
    // Determinism under rewinds and the history bound.
    {
        BridgeRun a, c;
        a.reset(1, 0), c.reset(1, 0);
        a.addJump(120), a.addBridge(300);
        a.advanceTo(800);
        c.advanceTo(140);
        CHECK(c.addJump(120));  // 20 ticks late: rewinds
        c.advanceTo(320);
        CHECK(c.addBridge(300));
        c.advanceTo(800);
        CHECK_EQ(bridgeHash(a.cur()), bridgeHash(c.cur()));
        CHECK(c.rewinds() == 2);
        CHECK(!c.addJump(800 - BridgeRun::kHistory));  // beyond the history
        CHECK(c.addJump(800 - BridgeRun::kHistory + 1));
        BridgeState h;
        CHECK(c.stateAt(790, &h) && h.tick == 790);
        CHECK(!c.stateAt(700, &h));
        CHECK(c.addJump(120));  // duplicate action: no effect, no error
        CHECK_EQ(c.jumps(), 2);
    }
    // Catch-up limit.
    {
        BridgeRun r;
        r.reset(0, 0);
        CHECK(!r.advanceTo(1000, 50));
        CHECK_EQ(r.cur().tick, 50);
        CHECK(r.advanceTo(60, 50));
    }
    // Retry / resume positions.
    {
        const BridgeSeg &S = b.seg[1];
        const int32_t rx = bridgeRestartX(1, (S.gaps[1].x + 10) * 100, 1);
        CHECK(rx < S.gaps[1].x * 100);
        CHECK(rx >= (S.gaps[0].x + S.gaps[0].w) * 100);
        CHECK_EQ(bridgeRestartX(1, 1000, -1), 1000);           // resume before the first checkpoint: stay
        CHECK(bridgeRestartX(1, 499 * 100, -1) <= 499 * 100);   // past every gap
        CHECK_EQ(bridgeRestartX(0, (S.gaps[0].x + 2) * 100, 0), 0 > (b.seg[0].gaps[0].x - b.retry_back_px) * 100 ? 0 : (b.seg[0].gaps[0].x - b.retry_back_px) * 100);
        // A retry from the restart point is still solvable.
        BridgeRun r;
        r.reset(1, rx);
        const int32_t te = (S.gaps[1].x * 100 - rx) / (int32_t)b.speed_cpx;
        r.addBridge((uint32_t)(te - 70 + b.lead_ms / kTickMs));
        r.advanceTo((uint32_t)(te + 150));
        CHECK(!r.cur().fell);
    }
    CHECK_EQ(bridgeRunner(0, 0), 0);
    CHECK_EQ(bridgeRunner(2, 0), 1);  // segment 3 swaps the runner
    BridgeState s;
    s.jump = 30;
    CHECK_EQ(bridgeY(s), b.jump_h_cpx);  // apex at half the jump
    s.jump = -1;
    CHECK_EQ(bridgeY(s), 0);
}

}  // namespace

int main() {
    relayTests();
    bridgeTests();
    return test_report("coop_game_test");
}
