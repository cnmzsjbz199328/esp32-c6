#include "coop_bot.h"

namespace coop {

void Bot::begin(uint32_t seed, const Skill &skill) {
    rng_ = seed ? seed : 1;
    sk_ = skill;
    plan_epoch_ = gap_epoch_ = 0xffff;
    plan_ball_ = 0xffffffff;
    ready_wait_ = false;
    presses_ = 0;
}

uint32_t Bot::rnd() {
    rng_ ^= rng_ << 13;
    rng_ ^= rng_ >> 17;
    rng_ ^= rng_ << 5;
    return rng_;
}

int32_t Bot::uniform(int32_t lo, int32_t hi) { return hi <= lo ? lo : lo + (int32_t)(rnd() % (uint32_t)(hi - lo + 1)); }

void Bot::press(Session &s, uint32_t edge, uint32_t now) {
    ++presses_;
    deliver(s, false, edge, now);
}

void Bot::deliver(Session &s, bool up, uint32_t edge, uint32_t now) {
    if (pend_) {  // one edge at a time, in order
        pend_ = false;
        if (pend_up_) s.actionUp(pend_edge_, now);
        else s.actionDown(pend_edge_, now);
    }
    if (!sk_.deliver_delay_ms) {
        if (up) s.actionUp(edge, now);
        else s.actionDown(edge, now);
        return;
    }
    pend_ = true;  // delivered later with its original edge time, like a debounced key
    pend_up_ = up;
    pend_edge_ = edge;
}

void Bot::tick(Session &s, uint32_t now) {
    if (pend_ && now - pend_edge_ >= sk_.deliver_delay_ms) {
        pend_ = false;
        if (pend_up_) s.actionUp(pend_edge_, now);
        else s.actionDown(pend_edge_, now);
    }
    const Phase p = s.phase();
    if (p == Phase::Invited) {
        s.answerInvite(true, now);
        return;
    }
    const uint8_t mine = (uint8_t)(1 << s.slot()), other = (uint8_t)(1 << (s.slot() ^ 1));
    if ((p == Phase::Lobby || p == Phase::Paused) && !s.linkLost()) {
        const bool want = !(s.ready() & mine) && (sk_.auto_lobby || p == Phase::Paused || (s.ready() & other));
        if (!want) {
            ready_wait_ = false;
            return;
        }
        if (!ready_wait_) {
            ready_wait_ = true;
            ready_seen_ = now;
        } else if (now - ready_seen_ >= sk_.ready_delay_ms) {
            ready_wait_ = false;
            if (p == Phase::Lobby) s.lobbyReady(now);
            else s.actionDown(now, now);
        }
        return;
    }
    ready_wait_ = false;
    if (p != Phase::Playing || s.frozen() || s.linkLost()) return;
    const RunDesc &r = s.run();
    const int32_t rms = s.runMs(now);
    if (r.level == LEVEL_SPLIT) {
        // My key serves the partner's runner: follow what it needs, call_delay_ms late.
        if (split_epoch_ != r.epoch) {
            split_epoch_ = r.epoch;
            split_want_ = false;
            split_since_ = now;
        }
        const bool want = splitWant(r.segment, s.split().cur(), s.slot() ^ 1);
        if (want != split_want_) {
            split_want_ = want;
            split_since_ = now;
        }
        const bool held = pend_ ? !pend_up_ : s.holding();
        if (held != split_want_ && now - split_since_ >= sk_.call_delay_ms) {
            if (split_want_) ++presses_;
            deliver(s, !split_want_, now, now);
        }
        return;
    }
    if (r.level == LEVEL_RELAY) {
        const uint32_t k = s.judge().nextBall();
        if (s.resolved() < k) return;
        if (plan_epoch_ != r.epoch || plan_ball_ != k) {
            plan_epoch_ = r.epoch;
            plan_ball_ = k;
            plan_ms_ = relay::arrival(r.segment, k) + uniform(-sk_.jitter_ms, sk_.jitter_ms);
            plan_skip_ = (rnd() % 1000) < sk_.miss_permille;
            plan_done_ = false;
        }
        if (!plan_done_ && !plan_skip_ && rms >= plan_ms_) {
            plan_done_ = true;
            press(s, now - (uint32_t)(rms - plan_ms_), now);  // pressed at the planned moment
        }
        return;
    }
    // BRIDGE
    const BridgeCfg &bc = config().bridge;
    const BridgeSeg &seg = bc.seg[r.segment];
    const BridgeState &c = s.bridge().cur();
    if (c.fell || c.done) return;
    if (gap_epoch_ != r.epoch) {
        gap_epoch_ = r.epoch;
        gap_done_ = 0;
        for (int g = 0; g < seg.ngaps && g < 8; ++g)
            gap_aim_[g] = seg.gaps[g].kind == GAP_JUMP ? uniform(-sk_.jump_jitter_px, sk_.jump_jitter_px)
                                                         : uniform(-sk_.bridge_jitter_ticks, sk_.bridge_jitter_ticks);
    }
    const bool runner = bridgeRunner(r.segment, r.first) == s.slot();
    for (int g = 0; g < seg.ngaps && g < 8; ++g) {
        const Gap &gp = seg.gaps[g];
        if (gap_done_ & (1 << g)) continue;
        if ((int32_t)(gp.x + gp.w) * 100 <= c.x) {
            gap_done_ |= (uint8_t)(1 << g);  // already behind the runner
            continue;
        }
        bool due = false;
        if (runner && gp.kind == GAP_JUMP) {
            due = c.jump < 0 && c.x >= (int32_t)(gp.x - 8 + gap_aim_[g]) * 100;
        } else if (!runner && gp.kind == GAP_BRIDGE) {
            due = ((int32_t)gp.x * 100 - c.x) / (int32_t)bc.speed_cpx <= 82 + gap_aim_[g];
        } else {
            continue;  // the partner's obstacle
        }
        if (due) {
            gap_done_ |= (uint8_t)(1 << g);
            if ((rnd() % 1000) >= sk_.miss_permille) press(s, now, now);  // miss_permille also skips bridge/jump presses
        }
        return;
    }
}

}  // namespace coop
