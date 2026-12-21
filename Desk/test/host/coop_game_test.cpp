// SOURCES: DeskOS/src/core/coop/coop_game.cpp DeskOS/src/core/coop/coop_config.cpp DeskOS/src/core/coop/coop_wire.cpp
// Star Relay rules: RELAY catch windows (boundaries, one press per ball, spam
// recovery, no early auto-hit), BRIDGE fixed-step replays proving every
// segment solvable with a measured input window, rewind determinism, history
// and catch-up bounds, retry positions.
#include <stdio.h>

#include <utility>
#include <vector>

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


// ---------------------------------------------------------------- SPLIT

// Plays one section with two splitWant() callers: player p follows what the partner's runner
// needs, `delay[p]` ticks late, and each edge takes effect lead ticks after it happened (as the
// session does). Returns the tick both runners were done, or 0.
struct SplitPlay {
    uint32_t done = 0;
    int falls[2] = {0, 0}, presses[2] = {0, 0};
    uint32_t waits = 0;  // ticks some runner spent waiting for a key after repeated falls
};
SplitPlay splitPlay(int seg, int d0, int d1, uint32_t limit, bool hold_always = false, bool never = false) {
    const SplitCfg &c = config().split;
    SplitRun r;
    r.reset(seg, 0);
    const int delay[2] = {d0, d1};
    std::vector<uint8_t> want[2];
    bool held[2] = {false, false};
    uint32_t last[2] = {0, 0};
    SplitPlay out;
    for (uint32_t t = 0; t < limit; ++t) {
        for (int p = 0; p < 2; ++p) {
            want[p].push_back(splitWant(seg, r.cur(), p ^ 1));
            bool w = (int)want[p].size() > delay[p] ? want[p][want[p].size() - 1 - delay[p]] : false;
            if (hold_always) w = true;
            if (never) w = false;
            if (w != held[p]) {
                uint32_t e = t + c.lead_ticks;
                if (last[p] && e <= last[p]) e = last[p] + 1;
                CHECK(r.addEdge(e, (uint8_t)p, w));
                last[p] = e;
                held[p] = w;
                if (w) ++out.presses[p];
            }
        }
        r.advanceTo(t + 1);
        if (r.cur().r[0].stop == SS_WAIT || r.cur().r[1].stop == SS_WAIT) ++out.waits;
        if (r.cur().done) {
            out.done = r.cur().end_tick;
            break;
        }
    }
    out.falls[0] = r.cur().r[0].falls, out.falls[1] = r.cur().r[1].falls;
    return out;
}

void splitTests() {
    const SplitCfg &c = config().split;
    // Layout sanity: every side ordered, inside the section, gaps have width, flags exist.
    for (int g = 0; g < kSegments; ++g)
        for (int p = 0; p < 2; ++p) {
            const SplitSide &d = c.sec[g].side[p];
            CHECK(d.n > 0 && d.n <= kMaxThings);
            for (int i = 0; i < d.n; ++i) {
                CHECK(d.t[i].x > 0 && d.t[i].x + d.t[i].w < c.sec[g].length);
                if (i) CHECK(d.t[i].x > d.t[i - 1].x);
                if (d.t[i].kind == SK_GAP) CHECK(d.t[i].w > 0);
            }
        }
    const int8_t none[2] = {-1, -1};
    auto stepN = [&](int seg, SplitState &s, int n, int8_t h0 = -1, int8_t h1 = -1) {
        const int8_t e[2] = {h0, h1};
        splitStep(seg, s, e);
        for (int i = 1; i < n; ++i) splitStep(seg, s, none);
    };
    // Section 1 teaches: without a bridge the runner waits at the edge and never falls.
    {
        SplitState s;
        splitStart(1, 0, &s);
        stepN(1, s, 2000);
        CHECK_EQ(s.r[0].stop, SS_EDGE);
        CHECK_EQ(s.r[1].stop, SS_EDGE);
        CHECK(s.r[0].x / 100 + c.body_px < 70 && s.r[1].x / 100 + c.body_px < 130);
        CHECK_EQ(s.r[0].falls + s.r[1].falls, 0);
        // ECHO holds (player 1 lights side 0): NOVA crosses; the light is ECHO's, not NOVA's.
        stepN(1, s, 1, -1, 1);
        CHECK(s.r[0].lit && !s.r[1].lit);
        stepN(1, s, 200);
        CHECK(s.r[0].x / 100 > 98);
        CHECK_EQ(s.r[0].falls, 0);
    }
    // Releasing on a bridge: it stands for grace_ticks, then the runner falls (only that runner).
    {
        SplitState s;
        splitStart(1, 0, &s);
        stepN(1, s, 1, -1, 1);
        uint32_t t = 0;
        while (s.r[0].x < 80 * 100 && t++ < 2000) splitStep(1, s, none);  // centre over the gap (70..98)
        stepN(1, s, 1, -1, 0);                                            // ECHO lets go
        stepN(1, s, c.grace_ticks - 1);
        CHECK(s.r[0].stop != SS_FALLEN);
        CHECK(splitBridge(s.r[0]));
        stepN(1, s, 1);
        CHECK_EQ(s.r[0].stop, SS_FALLEN);
        CHECK_EQ(s.r[1].falls, 0);  // the partner is not affected
        CHECK_EQ(s.r[0].flag, 10);
        stepN(1, s, c.respawn_ticks - 1);
        CHECK_EQ(s.r[0].stop, SS_FALLEN);
        stepN(1, s, 1);
        CHECK(s.r[0].stop == SS_WALK && s.r[0].x == 10 * 100);  // back at its last flag
    }
    // Pressing again within the grace keeps the bridge.
    {
        SplitState s;
        splitStart(1, 0, &s);
        stepN(1, s, 1, -1, 1);
        while (s.r[0].x < 75 * 100) splitStep(1, s, none);
        stepN(1, s, 1, -1, 0);
        stepN(1, s, c.grace_ticks - 2);
        stepN(1, s, 1, -1, 1);
        stepN(1, s, 200);
        CHECK_EQ(s.r[0].falls, 0);
    }
    // A lit wall stops the runner; it vanishes the moment the partner lets go.
    {
        SplitState s;
        splitStart(2, 0, &s);
        stepN(2, s, 600, -1, 1);  // ECHO holds all the time: NOVA meets the wall at 70
        CHECK_EQ(s.r[0].stop, SS_WALL);
        CHECK(s.r[0].x / 100 + c.body_px < 70);
        stepN(2, s, 1, -1, 0);
        CHECK_EQ(s.r[0].stop, SS_WALK);
        // A wall that lights up when the runner already overlaps it does not push it back.
        SplitState o;
        splitStart(2, 0, &o);
        while (o.r[0].x / 100 + c.body_px < 72) splitStep(2, o, none);
        stepN(2, o, 5, -1, 1);
        CHECK_EQ(o.r[0].stop, SS_WALK);
    }
    // Nobody presses: at most idle_falls falls, then the runner waits at its flag; one partner
    // edge sends it on.
    {
        SplitState s;
        splitStart(2, 0, &s);
        stepN(2, s, 6000);
        CHECK_EQ(s.r[1].falls, c.idle_falls);  // ECHO's first gap is at 70
        CHECK_EQ(s.r[1].stop, SS_WAIT);
        CHECK_EQ(s.r[0].falls, c.idle_falls);  // NOVA: no wall without light, then the gap at 124
        stepN(2, s, 1, 1, -1);                 // NOVA's key wakes ECHO
        CHECK_EQ(s.r[1].stop, SS_WALK);
        CHECK_EQ(s.r[0].stop, SS_WAIT);
    }
    // Prologue: each runner stops under its lamp until the partner lit it for lamp_ticks.
    {
        SplitState s;
        splitStart(0, 0, &s);
        stepN(0, s, 400);
        CHECK(s.r[0].stop == SS_LAMP && s.r[1].stop == SS_LAMP);
        stepN(0, s, 1, 1, -1);  // NOVA holds: ECHO's lamp
        stepN(0, s, c.lamp_ticks - 2);
        stepN(0, s, 1, 0, -1);  // one tick short
        CHECK(!s.r[1].lamp);
        stepN(0, s, 1, 1, -1);
        stepN(0, s, c.lamp_ticks);
        CHECK(s.r[1].lamp && !s.r[0].lamp);
        stepN(0, s, 200);
        CHECK_EQ(s.r[1].stop, SS_DONE);
        CHECK(!s.done);
        stepN(0, s, 1, -1, 1);
        stepN(0, s, 300);
        CHECK(s.done && s.end_tick > 0);
    }
    // The door for both in section 1 opens only when the other runner is there too.
    {
        SplitState s;
        splitStart(1, 0, &s);
        stepN(1, s, 1, 1, 1);  // both hold: no walls in section 1
        stepN(1, s, 700);
        CHECK(s.r[0].x / 100 + c.body_px <= 180 || s.r[1].x / 100 + c.body_px >= 175);
        CHECK_EQ(s.r[0].falls + s.r[1].falls, 0);
    }
    // Resume points: the last flags, side 1 in the high byte.
    {
        SplitState s, t;
        splitStart(2, 0, &s);
        s.r[0].flag = 288, s.r[1].flag = 110;
        const int16_t b = splitBase(2, s);
        CHECK_EQ(b, 3 | 2 << 8);
        splitStart(2, b, &t);
        CHECK(t.r[0].x == 288 * 100 && t.r[1].x == 110 * 100 && t.r[0].flag == 288);
        splitStart(2, 0, &t);
        CHECK_EQ(splitBase(2, t), 0);
    }
    // Every section can be played to the end by two followers, slow or quick; and it cannot be
    // played by never pressing or (except section 1) by always holding.
    const int delays[] = {0, 25, 80, 120, 160};
    for (int g = 0; g < kSegments; ++g) {
        for (int d : delays) {
            const SplitPlay a = splitPlay(g, d, d, 12000), b = splitPlay(g, d / 2, d, 12000);
            char m[48];
            snprintf(m, sizeof(m), "section %d delay %d", g, d);
            CHECK_MSG(a.done && b.done, m);
            if (d <= 80) CHECK_MSG(a.falls[0] + a.falls[1] == 0, m);
            printf("split section %d delay %3d ms: %5.1f s, falls %d/%d, presses %d/%d\n", g, d * 10,
                   a.done / 100.0, a.falls[0], a.falls[1], a.presses[0], a.presses[1]);
        }
        const SplitPlay n = splitPlay(g, 0, 0, 12000, false, true);
        CHECK(!n.done);
        CHECK(n.falls[0] <= c.idle_falls && n.falls[1] <= c.idle_falls);
        const SplitPlay h = splitPlay(g, 0, 0, 12000, true, false);
        CHECK(g == 2 ? !h.done : h.done);
    }
    // Determinism: late edges (inside the history) give the same result as edges on time.
    {
        SplitRun a, b;
        a.reset(2, 0), b.reset(2, 0);
        uint32_t rng = 12345;
        std::vector<std::pair<uint32_t, int>> ev;
        for (uint32_t t = 20; t < 3000; t += 20 + (rng = rng * 1664525u + 1013904223u) % 60) ev.push_back({t, (int)(rng >> 16) & 1});
        bool h[2] = {false, false};
        for (auto &e : ev) {  // on time
            a.advanceTo(e.first);
            h[e.second] = !h[e.second];
            CHECK(a.addEdge(e.first, (uint8_t)e.second, h[e.second]));
        }
        a.advanceTo(3200);
        CHECK_EQ(a.rewinds(), 0);
        h[0] = h[1] = false;
        for (auto &e : ev) {
            b.advanceTo(e.first + 30);  // 30 ticks late
            h[e.second] = !h[e.second];
            CHECK(b.addEdge(e.first, (uint8_t)e.second, h[e.second]));
        }
        b.advanceTo(3200);
        CHECK_EQ(splitHash(a.cur()), splitHash(b.cur()));
        CHECK(b.rewinds() > 50);
        CHECK(!b.addEdge(3200 - SplitRun::kHistory, 0, true));  // beyond the history
        CHECK(b.edges() <= SplitRun::kMaxEdges);                // old edges were dropped as it filled
        SplitState x;
        CHECK(b.stateAt(3190, &x) && x.tick == 3190);
        CHECK(!b.stateAt(3100, &x));
        CHECK(!b.advanceTo(5000, 50));  // catch-up limit
        CHECK_EQ(b.cur().tick, 3250);
    }
}

}  // namespace

int main() {
    relayTests();
    bridgeTests();
    splitTests();
    return test_report("coop_game_test");
}
