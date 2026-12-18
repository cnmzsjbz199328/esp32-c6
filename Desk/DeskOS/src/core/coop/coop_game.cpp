#include "coop_game.h"

#include "coop_wire.h"

namespace coop {

const char *outcomeName(Outcome o) {
    switch (o) {
        case Outcome::None: return "none";
        case Outcome::Miss: return "miss";
        case Outcome::SegClear: return "segment_clear";
        case Outcome::LevelClear: return "level_clear";
        case Outcome::Fall: return "fall";
    }
    return "?";
}

// ---------------------------------------------------------------- RELAY

namespace relay {
int32_t arrival(int seg, uint32_t ball) {
    const RelayCfg &c = config().relay;
    return (int32_t)c.lead_ms + (int32_t)ball * (int32_t)(c.flight_ms + c.rest_ms[seg]);
}
uint8_t segFirst(int seg, uint8_t first) { return (uint8_t)((first ^ config().relay.swap_first[seg]) & 1); }
uint8_t catcher(int seg, uint8_t first, uint32_t ball) { return (uint8_t)(segFirst(seg, first) ^ (ball & 1)); }
}  // namespace relay

void RelayJudge::reset(int seg, uint8_t first, uint8_t me) {
    seg_ = seg;
    first_ = first;
    me_ = me;
    next_ = relay::catcher(seg, first, 0) == me ? 0 : 1;
    lock_until_ = -0x40000000;
    spam_ = 0;
}

bool RelayJudge::down(int32_t t, uint32_t resolved, Verdict *v) {
    const RelayCfg &c = config().relay;
    if (t < lock_until_) {  // pressing during recovery restarts it
        lock_until_ = t + c.spam_ms;
        ++spam_;
        return false;
    }
    const int32_t a = relay::arrival(seg_, next_);
    const int32_t dt = t - a;
    if (resolved >= next_ && dt >= -(int32_t)c.normal_ms && dt <= (int32_t)c.normal_ms) {
        v->ball = (uint16_t)next_;
        v->dt = (int16_t)dt;
        v->result = (dt >= -(int32_t)c.perfect_ms && dt <= (int32_t)c.perfect_ms) ? RES_PERFECT : RES_NORMAL;
        next_ += 2;
        return true;
    }
    // Outside my window (early, between my balls, or the previous ball is not
    // resolved yet): never stored for later, starts the recovery.
    lock_until_ = t + c.spam_ms;
    ++spam_;
    return false;
}

bool RelayJudge::expire(int32_t t, uint32_t resolved, Verdict *v) {
    if (resolved < next_) return false;
    const int32_t a = relay::arrival(seg_, next_);
    if (t <= a + (int32_t)config().relay.normal_ms) return false;
    v->ball = (uint16_t)next_;
    v->result = RES_MISS;
    v->dt = 0;
    next_ += 2;
    return true;
}

// ---------------------------------------------------------------- BRIDGE

int32_t bridgeY(const BridgeState &s) {
    if (s.jump < 0) return 0;
    const BridgeCfg &b = config().bridge;
    const int32_t T = b.jump_ticks, j = s.jump;
    return (int32_t)((int64_t)b.jump_h_cpx * 4 * j * (T - j) / ((int64_t)T * T));
}

uint32_t bridgeHash(const BridgeState &s) {
    uint8_t buf[24];
    Writer w(buf, sizeof(buf));
    w.u32(s.tick);
    w.i32(s.x);
    w.i16(s.jump);
    w.u8(s.bphase);
    w.i16(s.bticks);
    w.u8((uint8_t)s.bgap);
    w.u8(s.fell);
    w.u8(s.done);
    w.u8((uint8_t)s.fell_gap);
    w.u32(s.end_tick);
    return fnv1a(buf, w.size());
}

uint8_t bridgeRunner(int seg, uint8_t first) { return (uint8_t)((first ^ config().bridge.seg[seg].runner_swap) & 1); }

int32_t bridgeRestartX(int seg, int32_t x, int fell_gap) {
    const BridgeCfg &b = config().bridge;
    const BridgeSeg &S = b.seg[seg];
    int g = fell_gap;
    if (g < 0 || g >= S.ngaps) {
        for (g = 0; g < S.ngaps; ++g)
            if ((int32_t)(S.gaps[g].x + S.gaps[g].w) * 100 > x) break;
    }
    int32_t rx;
    if (g >= S.ngaps) {
        rx = S.ngaps ? (int32_t)(S.gaps[S.ngaps - 1].x + S.gaps[S.ngaps - 1].w + 2) * 100 : 0;
        return x < rx ? x : rx;
    }
    const int32_t prev_end = g > 0 ? (int32_t)(S.gaps[g - 1].x + S.gaps[g - 1].w + 2) * 100 : 0;
    rx = (int32_t)(S.gaps[g].x - (int32_t)b.retry_back_px) * 100;
    if (rx < prev_end) rx = prev_end;
    if (rx < 0) rx = 0;
    return x < rx ? (x < 0 ? 0 : x) : rx;
}

void bridgeStep(int seg, BridgeState &s, bool jump, bool bridge) {
    const BridgeCfg &b = config().bridge;
    const BridgeSeg &S = b.seg[seg];
    const uint32_t tick = s.tick++;
    if (s.fell || s.done) return;
    if (jump && s.jump < 0) s.jump = 0;
    if (bridge && s.bphase == BR_IDLE) {
        s.bphase = BR_DEPLOY;
        s.bticks = 0;
        s.bgap = -1;
        for (int g = 0; g < S.ngaps; ++g)
            if (S.gaps[g].kind == GAP_BRIDGE && (int32_t)(S.gaps[g].x + S.gaps[g].w) * 100 > s.x) {
                s.bgap = (int8_t)g;
                break;
            }
    }
    s.x += b.speed_cpx;
    if (s.jump >= 0 && ++s.jump >= (int16_t)b.jump_ticks) s.jump = -1;
    if (s.bphase != BR_IDLE) {
        ++s.bticks;
        const int16_t deploy = (int16_t)(b.deploy_ms / kTickMs), open = (int16_t)(b.open_ms / kTickMs),
                      cool = (int16_t)(b.cool_ms / kTickMs);
        if (s.bphase == BR_DEPLOY && s.bticks >= deploy) s.bphase = BR_OPEN, s.bticks = 0;
        else if (s.bphase == BR_OPEN && s.bticks >= open) s.bphase = BR_COOL, s.bticks = 0;
        else if (s.bphase == BR_COOL && s.bticks >= cool) s.bphase = BR_IDLE, s.bticks = 0, s.bgap = -1;
    }
    if (s.jump < 0) {
        for (int g = 0; g < S.ngaps; ++g) {
            const int32_t x0 = (int32_t)S.gaps[g].x * 100, x1 = (int32_t)(S.gaps[g].x + S.gaps[g].w) * 100;
            if (s.x < x0 || s.x >= x1) continue;
            if (S.gaps[g].kind == GAP_BRIDGE && s.bphase == BR_OPEN && s.bgap == g) continue;
            s.fell = 1;
            s.fell_gap = (int8_t)g;
            s.end_tick = tick + 1;
            return;
        }
    }
    if (s.x >= (int32_t)S.length * 100) {
        s.done = 1;
        s.end_tick = tick + 1;
    }
}

void BridgeRun::reset(int seg, int32_t start_x) {
    seg_ = seg;
    cur_ = BridgeState();
    cur_.x = start_x;
    for (auto &h : hist_) h.tick = 0xffffffffu;
    njumps_ = nbridges_ = 0;
    rewinds_ = 0;
}

bool BridgeRun::contains(const uint32_t *arr, int n, uint32_t tick) const {
    for (int i = 0; i < n; ++i)
        if (arr[i] == tick) return true;
    return false;
}

bool BridgeRun::hasJump(uint32_t tick) const { return contains(jumps_, njumps_, tick); }

bool BridgeRun::advanceTo(uint32_t tick, uint32_t max_steps) {
    uint32_t steps = 0;
    while ((int32_t)(tick - cur_.tick) > 0) {
        if (steps++ >= max_steps) return false;
        hist_[cur_.tick % kHistory] = cur_;
        bridgeStep(seg_, cur_, contains(jumps_, njumps_, cur_.tick), contains(bridges_, nbridges_, cur_.tick));
    }
    return true;
}

bool BridgeRun::rewindTo(uint32_t tick) {
    const BridgeState &h = hist_[tick % kHistory];
    if (h.tick != tick) return false;
    const uint32_t target = cur_.tick;
    cur_ = h;
    ++rewinds_;
    return advanceTo(target);
}

bool BridgeRun::insert(uint32_t *arr, int *n, int cap, uint32_t tick) {
    if (contains(arr, *n, tick)) return true;  // the same action twice is one action
    if (tick < cur_.tick) {
        if (cur_.tick - tick >= (uint32_t)kHistory || hist_[tick % kHistory].tick != tick) return false;
    }
    if (*n >= cap) return false;
    arr[(*n)++] = tick;
    if (tick < cur_.tick) return rewindTo(tick);
    return true;
}

bool BridgeRun::addJump(uint32_t tick) { return insert(jumps_, &njumps_, kMaxJumps, tick); }
bool BridgeRun::addBridge(uint32_t tick) { return insert(bridges_, &nbridges_, kMaxBridges, tick); }

bool BridgeRun::stateAt(uint32_t tick, BridgeState *out) const {
    if (tick == cur_.tick) {
        *out = cur_;
        return true;
    }
    if (tick > cur_.tick || cur_.tick - tick >= (uint32_t)kHistory) return false;
    const BridgeState &h = hist_[tick % kHistory];
    if (h.tick != tick) return false;
    *out = h;
    return true;
}

// ---------------------------------------------------------------- SPLIT

namespace {
uint16_t satInc(uint16_t v) { return v < 0x7fff ? (uint16_t)(v + 1) : v; }

void splitFall(SplitRunner &q) {
    q.stop = SS_FALLEN;
    q.t = config().split.respawn_ticks;
    ++q.falls;
    if (q.idle < 255) ++q.idle;
}

void splitMove(const SplitSec &S, SplitState &s, int p) {
    const SplitCfg &c = config().split;
    const SplitSide &d = S.side[p];
    SplitRunner &q = s.r[p];
    if (q.stop == SS_DONE) return;
    if (q.stop == SS_FALLEN) {
        if (q.t > 1) {
            --q.t;
            return;
        }
        q.t = 0;
        q.x = (int32_t)q.flag * 100;
        // Nobody helps: no endless retries. One partner key edge sends it on again.
        q.stop = q.idle >= c.idle_falls ? SS_WAIT : SS_WALK;
        return;
    }
    if (q.stop == SS_WAIT && q.idle) return;
    q.stop = SS_WALK;
    const int32_t front = q.x + (int32_t)c.body_px * 100, next = front + c.speed_cpx;
    const SplitRunner &o2 = s.r[p ^ 1];
    for (int i = 0; i < d.n && i < kMaxThings; ++i) {
        const SplitThing &o = d.t[i];
        const int32_t ox = (int32_t)o.x * 100;
        const bool reach = front < ox && next >= ox;
        switch (o.kind) {
            case SK_GAP:
                if (o.arg && reach && !splitBridge(q)) q.stop = SS_EDGE;
                break;
            case SK_WALL:
                if (q.lit && reach) q.stop = SS_WALL;
                break;
            case SK_SYNC:
                if (reach && o2.x + (int32_t)c.body_px * 100 + c.speed_cpx < ox) q.stop = SS_SYNC;
                break;
            case SK_LAMP:
                if (!q.lamp && q.x < ox && q.x + c.speed_cpx >= ox) q.stop = SS_LAMP;
                break;
            default: break;
        }
    }
    if (q.stop == SS_WALK) q.x += c.speed_cpx;
    for (int i = 0; i < d.n && i < kMaxThings; ++i) {
        const SplitThing &o = d.t[i];
        const int32_t ox = (int32_t)o.x * 100;
        if (o.kind == SK_FLAG && q.x >= ox && o.x > q.flag) q.flag = o.x;
        if (o.kind == SK_GAP && q.x >= ox && q.x < (int32_t)(o.x + o.w) * 100 && !splitBridge(q)) {
            splitFall(q);
            return;
        }
    }
    if (q.x >= (int32_t)S.length * 100) {
        q.x = (int32_t)S.length * 100;
        q.stop = SS_DONE;
    }
}
}  // namespace

// dark counts the ticks since the release, from 1: the bridge stands grace_ticks more ticks.
bool splitBridge(const SplitRunner &q) { return q.lit || q.dark <= config().split.grace_ticks; }

uint32_t splitHash(const SplitState &s) {
    uint8_t buf[64];
    Writer w(buf, sizeof(buf));
    w.u32(s.tick);
    w.u8(s.hold[0]), w.u8(s.hold[1]);
    for (const SplitRunner &q : s.r) {
        w.i32(q.x), w.i16(q.flag), w.u8(q.stop), w.u8(q.lit), w.u8(q.lamp), w.u8(q.idle);
        w.u16(q.dark), w.u16(q.lit_for), w.u16(q.t), w.u16(q.falls);
    }
    w.u8(s.done);
    w.u32(s.end_tick);
    return fnv1a(buf, w.size());
}

int16_t splitBase(int seg, const SplitState &s) {
    const SplitSec &S = config().split.sec[seg];
    int16_t base = 0;
    for (int p = 0; p < 2; ++p) {
        int k = 0, idx = 0;
        for (int i = 0; i < S.side[p].n && i < kMaxThings; ++i) {
            if (S.side[p].t[i].kind != SK_FLAG) continue;
            ++k;
            if (S.side[p].t[i].x == s.r[p].flag) idx = k;
        }
        base = (int16_t)(base | idx << (8 * p));
    }
    return base;
}

void splitStart(int seg, int16_t base, SplitState *s) {
    const SplitSec &S = config().split.sec[seg];
    *s = SplitState();
    for (int p = 0; p < 2; ++p) {
        const int idx = ((uint16_t)base >> (8 * p)) & 0xff;
        int k = 0;
        for (int i = 0; i < S.side[p].n && i < kMaxThings && idx; ++i) {
            if (S.side[p].t[i].kind != SK_FLAG || ++k != idx) continue;
            s->r[p].flag = S.side[p].t[i].x;
            s->r[p].x = (int32_t)S.side[p].t[i].x * 100;
        }
    }
}

void splitStep(int seg, SplitState &s, const int8_t edge[2]) {
    const SplitCfg &c = config().split;
    const SplitSec &S = c.sec[seg];
    const uint32_t tick = s.tick++;
    if (s.done) return;
    for (int p = 0; p < 2; ++p)
        if (edge[p] >= 0) s.hold[p] = (uint8_t)(edge[p] ? 1 : 0);
    for (int p = 0; p < 2; ++p) {  // side p is lit by player p^1
        SplitRunner &q = s.r[p];
        const uint8_t on = s.hold[p ^ 1];
        if (on != q.lit) q.idle = 0;  // a partner key edge wakes a waiting runner
        q.lit = on;
        q.dark = on ? 0 : satInc(q.dark);
        q.lit_for = on ? satInc(q.lit_for) : 0;
        if (q.lit_for >= c.lamp_ticks) q.lamp = 1;
    }
    for (int p = 0; p < 2; ++p) splitMove(S, s, p);
    if (s.r[0].stop == SS_DONE && s.r[1].stop == SS_DONE) {
        s.done = 1;
        s.end_tick = tick + 1;
    }
}

bool splitWant(int seg, const SplitState &s, int side) {
    const SplitCfg &c = config().split;
    const SplitSide &d = c.sec[seg].side[side & 1];
    const SplitRunner &q = s.r[side & 1];
    if (q.stop == SS_DONE || q.stop == SS_FALLEN) return false;
    if (q.stop == SS_WAIT) return (s.tick / 60) % 2;  // keep pressing until it walks again
    const int32_t px = q.x / 100, front = px + c.body_px;
    for (int i = 0; i < d.n && i < kMaxThings; ++i) {  // on (or stepping onto) a bridge: hold on
        const SplitThing &o = d.t[i];
        if (o.kind == SK_GAP && px >= o.x - c.body_px && px < o.x + o.w) return true;
    }
    for (int i = 0; i < d.n && i < kMaxThings; ++i) {  // otherwise the next thing ahead decides
        const SplitThing &o = d.t[i];
        if (o.kind == SK_LAMP && !q.lamp) return true;
        if (o.kind == SK_GAP && o.x >= front) return o.x - front < 94;
        if (o.kind == SK_WALL && o.x > front) return false;
    }
    return false;
}

void SplitRun::reset(int seg, int16_t base) {
    seg_ = seg;
    splitStart(seg, base, &cur_);
    for (auto &h : hist_) h.tick = 0xffffffffu;
    nedges_ = 0;
    rewinds_ = 0;
}

bool SplitRun::advanceTo(uint32_t tick, uint32_t max_steps) {
    uint32_t steps = 0;
    while ((int32_t)(tick - cur_.tick) > 0) {
        if (steps++ >= max_steps) return false;
        hist_[cur_.tick % kHistory] = cur_;
        int8_t e[2] = {-1, -1};
        for (int i = 0; i < nedges_; ++i)
            if (edges_[i].tick == cur_.tick) e[edges_[i].player & 1] = (int8_t)edges_[i].down;
        splitStep(seg_, cur_, e);
    }
    return true;
}

bool SplitRun::rewindTo(uint32_t tick) {
    const SplitState &h = hist_[tick % kHistory];
    if (h.tick != tick) return false;
    const uint32_t target = cur_.tick;
    cur_ = h;
    ++rewinds_;
    return advanceTo(target);
}

void SplitRun::prune() {  // a rewind never goes back further than the history
    int k = 0;
    for (int i = 0; i < nedges_; ++i)
        if ((int32_t)(edges_[i].tick + kHistory - cur_.tick) >= 0) edges_[k++] = edges_[i];
    nedges_ = k;
}

bool SplitRun::addEdge(uint32_t tick, uint8_t player, bool down) {
    player &= 1;
    for (int i = 0; i < nedges_; ++i)
        if (edges_[i].tick == tick && edges_[i].player == player) return true;  // the same edge twice
    const bool past = (int32_t)(tick - cur_.tick) < 0;
    if (past && (cur_.tick - tick >= (uint32_t)kHistory || hist_[tick % kHistory].tick != tick)) return false;
    if (nedges_ >= kMaxEdges) prune();
    if (nedges_ >= kMaxEdges) return false;
    edges_[nedges_++] = Edge{tick, player, (uint8_t)(down ? 1 : 0)};
    return past ? rewindTo(tick) : true;
}

bool SplitRun::stateAt(uint32_t tick, SplitState *out) const {
    if (tick == cur_.tick) {
        *out = cur_;
        return true;
    }
    if ((int32_t)(tick - cur_.tick) > 0 || cur_.tick - tick >= (uint32_t)kHistory) return false;
    const SplitState &h = hist_[tick % kHistory];
    if (h.tick != tick) return false;
    *out = h;
    return true;
}

}  // namespace coop
