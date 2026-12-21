#include "coop_session.h"

#include <string.h>

namespace coop {

using namespace timing;

namespace {
constexpr uint32_t kMinJumpGapTicks = 10;  // runner presses closer than 100 ms are one press (review 44 L1)

bool after(uint32_t now, uint32_t t) { return (int32_t)(now - t) >= 0; }
uint16_t nextRel(uint16_t r) { return (uint16_t)(r + 1) == 0 ? 1 : (uint16_t)(r + 1); }

uint32_t relayHash(uint16_t epoch, uint8_t seg, uint16_t attempt, int16_t charge, uint32_t next) {
    uint8_t b[12];
    Writer w(b, sizeof(b));
    w.u16(epoch);
    w.u8(seg);
    w.u16(attempt);
    w.i16(charge);
    w.u32(next);
    return fnv1a(b, w.size());
}

int16_t relayCheckpoint(int seg) { return seg <= 0 ? 0 : (int16_t)config().relay.target[seg - 1]; }
}  // namespace

const Mac kBroadcast = {{0xff, 0xff, 0xff, 0xff, 0xff, 0xff}};

bool Mac::operator==(const Mac &o) const { return memcmp(b, o.b, 6) == 0; }
bool Mac::zero() const {
    for (uint8_t v : b)
        if (v) return false;
    return true;
}
int macCmp(const Mac &a, const Mac &b) { return memcmp(a.b, b.b, 6); }
void macCode(const Mac &m, char out[5]) {
    static const char hex[] = "0123456789ABCDEF";
    out[0] = hex[m.b[4] >> 4], out[1] = hex[m.b[4] & 15], out[2] = hex[m.b[5] >> 4], out[3] = hex[m.b[5] & 15];
    out[4] = 0;
}

const char *phaseName(Phase p) {
    static const char *const k[] = {"idle",    "discover", "inviting", "invited", "lobby",       "preparing",
                                    "countdown", "playing", "run_end", "paused",  "level_clear", "ended"};
    return (uint8_t)p < sizeof(k) / sizeof(k[0]) ? k[(uint8_t)p] : "?";
}

const char *whyName(Why w) {
    switch (w) {
        case Why::None: return "none";
        case Why::User: return "user";
        case Why::Alert: return "alert";
        case Why::Link: return "link";
        case Why::Sync: return "sync";
    }
    return "?";
}

// ---------------------------------------------------------------- setup

void Session::begin(const Mac &self, uint32_t nonce, const char *fw, Transport *t, uint32_t now) {
    self_ = self;
    nonce_ = nonce;
    rng_ = nonce ^ ((uint32_t)self.b[2] << 24 | (uint32_t)self.b[3] << 16 | (uint32_t)self.b[4] << 8 | self.b[5]);
    if (!rng_) rng_ = 1;
    memset(fw_, 0, sizeof(fw_));
    if (fw) strncpy(fw_, fw, sizeof(fw_) - 1);
    t_ = t;
    now_ = now;
    reset();
}

void Session::setHello(const Hello &h) {
    hello_override_ = h;
    have_override_ = true;
}

void Session::reset() {
    phase_ = Phase::Idle;
    end_ = End::None;
    reject_ = Reject::None;
    npeers_ = 0;
    disc_on_ = false;
    session_ = 0;
    memset(&partner_, 0, sizeof(partner_));
    host_ = false;
    journey_ = false;
    slot_ = 0;
    epoch_ = 0;
    nout_ = 0;
    next_rel_ = last_rx_rel_ = out_last_rel_ = 0;
    link_lost_ = offline_ = got_session_packet_ = reply_pending_ = false;
    off_ = 0;
    clock_ok_ = false;
    best_rtt_ = 0;
    nsamples_ = sample_i_ = 0;
    hs_ = StateMsg();
    have_hs_ = state_dirty_ = false;
    run_ = RunDesc();
    resume_ = RunDesc();
    frozen_ = false;
    fb_ = Feedback();
    split_progress_ = 0;
    my_hold_ = false;
}

Hello Session::hello() const {
    if (have_override_) return hello_override_;
    Hello h;
    h.game_id = kGameId;
    h.config_ver = kConfigVersion;
    h.config_hash = configHash();
    h.caps = kCapsRequired;
    h.nonce = nonce_;
    memcpy(h.fw, fw_, sizeof(h.fw));
    return h;
}

Reject Session::check(const Hello &h) const {
    const Hello me = hello();
    if (h.game_id != me.game_id) return Reject::Game;
    if (h.config_ver != me.config_ver || h.config_hash != me.config_hash) return Reject::Config;
    if ((h.caps & kCapsRequired) != kCapsRequired) return Reject::Caps;
    return Reject::None;
}

void Session::note(NoteKind k, int32_t a, int32_t b) {
    if (note_n_ == 8) {  // drop the oldest
        note_r_ = (note_r_ + 1) % 8;
        --note_n_;
    }
    notes_[(note_r_ + note_n_++) % 8] = Note{k, a, b};
}

bool Session::popNote(Note *n) {
    if (!note_n_) return false;
    *n = notes_[note_r_];
    note_r_ = (note_r_ + 1) % 8;
    --note_n_;
    return true;
}

// ---------------------------------------------------------------- transport

void Session::sendRaw(const Mac &dst, Type t, const uint8_t *payload, size_t len, uint16_t rel, uint32_t session) {
    Header h;
    h.type = t;
    h.flags = (uint8_t)((host_ && inSession() ? F_HOST : 0) | (rel ? F_RELIABLE : 0));
    h.len = (uint16_t)len;
    h.session = session;
    h.epoch = epoch_;
    h.seq = ++seq_;
    h.ack = last_rx_rel_;
    h.rel = rel;
    h.tick = inSession() ? stime(now_) : now_;
    uint8_t buf[kMaxPacket];
    Writer w(buf, sizeof(buf));
    putHeader(w, h);
    if (len) w.bytes(payload, len);
    if (!w.ok() || !t_) return;
    t_->send(dst, buf, w.size());
    ++st_.tx;
}

template <class P>
void Session::sendTo(const Mac &dst, Type t, const P &p, uint32_t session) {
    uint8_t pl[64];
    Writer w(pl, sizeof(pl));
    p.put(w);
    if (w.ok()) sendRaw(dst, t, pl, w.size(), 0, session);
}

template <class P>
bool Session::sendReliable(Type t, const P &p) {
    static_assert(P::kSize <= sizeof(Out::data), "reliable payload too large");
    if (nout_ >= kOutbox) {
        ++st_.rel_overflow;
        return false;
    }
    Out &o = out_[nout_++];
    Writer w(o.data, sizeof(o.data));
    p.put(w);
    o.len = (uint8_t)w.size();
    o.type = t;
    o.rel = next_rel_ = nextRel(next_rel_);
    out_last_rel_ = o.rel;
    o.sent = now_;
    sendRaw(partner_, t, o.data, o.len, o.rel, session_);
    return true;
}

void Session::sendAck() { sendRaw(partner_, Type::Ack, nullptr, 0, 0, session_); }

void Session::retransmit(uint32_t now) {
    for (int i = 0; i < nout_; ++i) {
        Out &o = out_[i];
        if (now - o.sent < kRetransmitMs) continue;
        o.sent = now;
        ++st_.retransmits;
        sendRaw(partner_, o.type, o.data, o.len, o.rel, session_);
    }
}

// ---------------------------------------------------------------- discovery / invitation

void Session::startDiscovery(uint32_t now) {
    if (inSession()) return;
    now_ = now;
    phase_ = Phase::Discover;
    end_ = End::None;
    disc_on_ = true;
    disc_until_ = now + kDiscoverTimeoutMs;
    disc_next_ = now;
    npeers_ = 0;
}

void Session::stopDiscovery() { disc_on_ = false; }

bool Session::discovering(uint32_t now) const {
    return phase_ == Phase::Discover && disc_on_ && !after(now, disc_until_);
}

void Session::addPeer(const Mac &m, const Hello &h, uint32_t now) {
    int i = 0;
    for (; i < npeers_; ++i)
        if (peers_[i].mac == m) break;
    if (i == npeers_) {
        if (npeers_ < kMaxPeers) {
            ++npeers_;
        } else {  // replace the one seen least recently
            i = 0;
            for (int j = 1; j < npeers_; ++j)
                if ((int32_t)(peers_[j].seen - peers_[i].seen) < 0) i = j;
        }
    }
    peers_[i].mac = m;
    peers_[i].hello = h;
    peers_[i].seen = now;
    peers_[i].why = check(h);
}

bool Session::invite(const Mac &mac, uint32_t now) {
    now_ = now;
    if (phase_ != Phase::Discover) return false;
    for (int i = 0; i < npeers_; ++i) {
        if (peers_[i].mac != mac) continue;
        if (peers_[i].why != Reject::None) return false;
        do {
            rng_ = rng_ * 1664525u + 1013904223u;
        } while (!rng_);
        invite_session_ = rng_;
        invite_to_ = mac;
        phase_ = Phase::Inviting;
        reject_ = Reject::None;
        invite_until_ = now + kInviteTimeoutMs;
        invite_next_ = now + kInviteRetryMs;
        sendTo(mac, Type::Invite, hello(), invite_session_);
        return true;
    }
    return false;
}

void Session::cancelInvite(uint32_t now) {
    now_ = now;
    if (phase_ != Phase::Inviting) return;
    ByeMsg b;
    b.reason = (uint8_t)ByeReason::Exit;
    for (int i = 0; i < 2; ++i) sendTo(invite_to_, Type::Bye, b, invite_session_);  // closes their prompt
    phase_ = Phase::Discover;
    reject_ = Reject::None;
    if (!disc_on_) {
        disc_on_ = true;
        disc_until_ = now + kDiscoverTimeoutMs;
        disc_next_ = now;
    }
}

void Session::answerInvite(bool accept, uint32_t now) {
    now_ = now;
    if (phase_ != Phase::Invited) return;
    InviteReply rp;
    rp.hello = hello();
    if (accept) {
        establish(invited_by_, invite_session_, now);
        rp.accept = 1;
        reply_pending_ = true;
        reply_next_ = now + kInviteRetryMs;
        sendTo(partner_, Type::InviteReply, rp, session_);
    } else {
        rp.reason = Reject::Declined;
        sendTo(invited_by_, Type::InviteReply, rp, invite_session_);
        phase_ = Phase::Discover;
    }
}

void Session::establish(const Mac &partner, uint32_t session, uint32_t now) {
    partner_ = partner;
    session_ = session;
    host_ = macCmp(self_, partner) < 0;  // stable order: the lower STA MAC hosts
    slot_ = host_ ? 0 : 1;
    nout_ = 0;
    next_rel_ = last_rx_rel_ = out_last_rel_ = 0;
    last_rx_ = now;
    link_lost_ = offline_ = got_session_packet_ = reply_pending_ = false;
    epoch_ = 1;
    off_ = 0;
    clock_ok_ = host_;
    nsamples_ = sample_i_ = 0;
    best_rtt_ = 0;
    hs_ = StateMsg();
    hs_.phase = WP_LOBBY;
    split_progress_ = 0;
    have_hs_ = host_;
    hs_seq_ = 0;
    run_ = RunDesc();
    resume_ = RunDesc();
    phase_ = Phase::Lobby;
    phase_at_ = now;
    disc_on_ = false;
    frozen_ = false;
    state_dirty_ = true;
    last_hb_ = now - kHeartbeatMs;
    last_state_tx_ = now - kStateIdleMs;
    note(NoteKind::PairConfirmed, host_);
}

void Session::leave(ByeReason r, uint32_t now) {
    now_ = now;
    ByeMsg b;
    b.reason = (uint8_t)r;
    if (inSession()) {
        for (int i = 0; i < 3; ++i) sendTo(partner_, Type::Bye, b, session_);
    } else if (phase_ == Phase::Inviting) {
        sendTo(invite_to_, Type::Bye, b, invite_session_);
    } else if (phase_ == Phase::Invited) {
        InviteReply rp;
        rp.reason = Reject::Declined;
        rp.hello = hello();
        sendTo(invited_by_, Type::InviteReply, rp, invite_session_);
    }
    phase_ = Phase::Ended;
    end_ = End::LocalExit;
    disc_on_ = false;
}

// ---------------------------------------------------------------- receive

void Session::onPacket(const Mac &src, const uint8_t *d, size_t n, uint32_t now) {
    now_ = now;
    Header h;
    const Decode r = decodeHeader(d, n, &h);
    if (r != Decode::Ok) {
        ++st_.decode_err[(uint8_t)r & 7];
        // A different protocol major: tell an inviting device why we cannot play.
        if (r == Decode::BadVersion && n >= kHeaderLen && d[4] == (uint8_t)Type::Invite) {
            InviteReply rp;
            rp.reason = Reject::Version;
            rp.hello = hello();
            const uint32_t s = (uint32_t)d[8] | (uint32_t)d[9] << 8 | (uint32_t)d[10] << 16 | (uint32_t)d[11] << 24;
            sendTo(src, Type::InviteReply, rp, s);
            note(NoteKind::Incompatible, (int32_t)Reject::Version);
        }
        return;
    }
    ++st_.rx;
    Reader rd(d + kHeaderLen, h.len);
    switch (h.type) {
        case Type::Discover: {
            Hello hh;
            if (!hh.get(rd)) return;
            if (phase_ == Phase::Discover) addPeer(src, hh, now);
            return;
        }
        case Type::Invite: onInvite(src, h, rd, now); return;
        case Type::InviteReply: onReply(src, h, rd, now); return;
        default: onSessionPacket(src, h, rd, now); return;
    }
}

void Session::onInvite(const Mac &src, const Header &h, Reader &rd, uint32_t now) {
    Hello hh;
    if (!hh.get(rd)) return;
    auto reply = [&](bool accept, Reject reason, uint32_t sess) {
        InviteReply rp;
        rp.accept = accept;
        rp.reason = reason;
        rp.hello = hello();
        sendTo(src, Type::InviteReply, rp, sess);
    };
    const Reject why = check(hh);
    if (why != Reject::None) {
        if (phase_ == Phase::Discover) addPeer(src, hh, now);
        note(NoteKind::Incompatible, (int32_t)why);
        reply(false, why, h.session);
        return;
    }
    if (inSession()) {
        if (src == partner_ && h.session == session_) {  // the inviter missed our accept
            reply(true, Reject::None, session_);
            return;
        }
        if (!(src == partner_ && link_lost_)) {
            reply(false, Reject::Busy, h.session);
            return;
        }
        // Our partner restarted and invites again: drop the dead session.
        const Stats keep = st_;
        reset();
        st_ = keep;
        phase_ = Phase::Discover;
    }
    if (phase_ == Phase::Inviting) {
        if (src != invite_to_) {
            reply(false, Reject::Busy, h.session);
        } else if (macCmp(src, self_) < 0) {  // both invited: the future host's invitation wins
            establish(src, h.session, now);
            reply(true, Reject::None, session_);
            reply_pending_ = true;
            reply_next_ = now + kInviteRetryMs;
        }
        return;
    }
    if (phase_ == Phase::Invited) {
        if (src == invited_by_ && h.session == invite_session_) invite_until_ = now + kInvitedTimeoutMs;
        else reply(false, Reject::Busy, h.session);
        return;
    }
    if (phase_ != Phase::Discover) {
        reply(false, Reject::Busy, h.session);
        return;
    }
    addPeer(src, hh, now);
    phase_ = Phase::Invited;
    invited_by_ = src;
    invite_session_ = h.session;
    invite_until_ = now + kInvitedTimeoutMs;
    note(NoteKind::InviteIn);
}

void Session::onReply(const Mac &src, const Header &h, Reader &rd, uint32_t now) {
    InviteReply rp;
    if (!rp.get(rd)) return;
    if (phase_ == Phase::Inviting && src == invite_to_ && h.session == invite_session_) {
        const Reject why = rp.accept ? check(rp.hello) : rp.reason;
        if (rp.accept && why == Reject::None) {
            establish(src, invite_session_, now);
            return;
        }
        reject_ = why == Reject::None ? Reject::Declined : why;
        phase_ = Phase::Discover;
        note(NoteKind::Rejected, (int32_t)reject_);
        return;
    }
    if (inSession() && src == partner_ && h.session == session_) {
        last_rx_ = now;  // the invitee repeating its accept
        return;
    }
    ++st_.wrong_session;
}

void Session::onSessionPacket(const Mac &src, const Header &h, Reader &rd, uint32_t now) {
    if (!inSession()) {
        if (h.type == Type::Bye && phase_ == Phase::Invited && src == invited_by_ && h.session == invite_session_)
            phase_ = Phase::Discover;  // the inviter gave up
        else
            ++st_.wrong_session;
        return;
    }
    if (src != partner_) {
        ++st_.wrong_peer;
        return;
    }
    if (h.session != session_) {
        ++st_.wrong_session;
        return;
    }
    if (h.type == Type::Bye) {
        ByeMsg b;
        b.get(rd);
        phase_ = Phase::Ended;
        end_ = End::PartnerLeft;
        note(NoteKind::PartnerLeft, b.reason);
        return;
    }
    last_rx_ = now;
    got_session_packet_ = true;
    reply_pending_ = false;
    if (link_lost_) {
        link_lost_ = false;
        offline_ = false;
        note(NoteKind::LinkBack);
        state_dirty_ = true;
        if (!host_ && (phase_ == Phase::Countdown || phase_ == Phase::Playing)) {
            sync_sent_ = false;  // the host may not have noticed (one-way loss): ask for a resync
            clientSync(now);
        }
    }
    if (h.ack) {  // drop acknowledged reliable messages, keep the order of the rest
        int k = 0;
        for (int i = 0; i < nout_; ++i)
            if ((int16_t)(out_[i].rel - h.ack) > 0) out_[k++] = out_[i];
        nout_ = k;
    }
    if (h.rel) {
        if (h.rel == nextRel(last_rx_rel_)) {
            last_rx_rel_ = h.rel;
            deliver(h, rd, now);
            if (host_ && have_pending_horizon_ && (int16_t)(last_rx_rel_ - pending_horizon_rel_) >= 0) {
                have_pending_horizon_ = false;
                if ((int32_t)(pending_horizon_ - horizon_) > 0) horizon_ = pending_horizon_;
            }
        } else if ((int16_t)(h.rel - last_rx_rel_) <= 0) {
            ++st_.dup_rel;
        } else {
            ++st_.gap_rel;  // go-back-N: the sender repeats in order
        }
        if (inSession()) sendAck();
        return;
    }
    switch (h.type) {
        case Type::Ping:
            if (host_) {
                Ping p;
                if (!p.get(rd)) return;
                Pong q;
                q.t0 = p.t0;
                q.t1 = stime(now);
                sendTo(partner_, Type::Pong, q, session_);
                if (h.epoch == epoch_ && run_.epoch == epoch_) {
                    if ((int16_t)(last_rx_rel_ - p.rel_upto) >= 0) {
                        if ((int32_t)(p.horizon - horizon_) > 0) horizon_ = p.horizon;
                    } else {  // inputs still in flight: apply once they are delivered
                        have_pending_horizon_ = true;
                        pending_horizon_ = p.horizon;
                        pending_horizon_rel_ = p.rel_upto;
                    }
                }
            }
            break;
        case Type::Pong:
            if (!host_) {
                Pong q;
                if (!q.get(rd)) return;
                const uint32_t rtt = now - q.t0;
                if (rtt > kMaxRttMs) return;
                samples_[sample_i_] = Sample{rtt, (int32_t)(q.t1 + rtt / 2 - now)};
                sample_i_ = (sample_i_ + 1) % 8;
                if (nsamples_ < 8) ++nsamples_;
                int best = 0;
                for (int i = 1; i < nsamples_; ++i)
                    if (samples_[i].rtt < samples_[best].rtt) best = i;
                off_ = samples_[best].off;
                best_rtt_ = samples_[best].rtt;
                clock_ok_ = true;
            }
            break;
        case Type::State:
            if (!host_) {
                StateMsg s;
                if (!s.get(rd)) return;
                clientState(h, s, now);
            }
            break;
        default: break;
    }
}

void Session::deliver(const Header &h, Reader &rd, uint32_t now) {
    switch (h.type) {
        case Type::Prepare: {
            RunMsg m;
            if (host_ || !m.get(rd)) return;
            if ((int16_t)(m.epoch - epoch_) < 0 || (m.epoch == epoch_ && run_.epoch == m.epoch)) {
                if ((int16_t)(m.epoch - epoch_) < 0) ++st_.stale_epoch;
                return;  // old, or already adopted from a STATE
            }
            RunDesc d;
            d.level = m.level, d.segment = m.segment, d.first = m.first, d.reason = (Why)m.reason;
            d.attempt = m.attempt, d.base = m.base;
            clientAdopt(m.epoch, d, now);
            return;
        }
        case Type::Ready: {
            ReadyMsg m;
            if (!host_ || !m.get(rd)) return;
            if (m.epoch != epoch_ || phase_ != Phase::Preparing) {
                if (m.epoch != epoch_) ++st_.stale_epoch;
                return;
            }
            run_ready_ = true;
            commitRun(now);
            return;
        }
        case Type::Commit: {
            CommitMsg m;
            if (host_ || !m.get(rd)) return;
            if (m.epoch != epoch_ || run_.epoch != m.epoch) {
                ++st_.stale_epoch;
                return;
            }
            if (!run_.committed) {
                run_.start = m.start;
                run_.committed = true;
                if (phase_ == Phase::Preparing) phase_ = Phase::Countdown;
                if ((int32_t)(stime(now) - m.start) > (int32_t)kCommitLateMs) clientSync(now);  // too late to join safely
            }
            return;
        }
        case Type::Input: {
            InputMsg in;
            if (!host_ || !in.get(rd)) return;
            hostInput(in, now);
            return;
        }
        case Type::Event: {
            InputMsg ev;
            if (host_ || !ev.get(rd)) return;
            if (ev.epoch != epoch_ || run_.epoch != epoch_) {
                ++st_.stale_epoch;
                return;
            }
            // events_rx_ counts events applied to the sim; a rejected one means this client is
            // out of date until the resync, so its hash is not comparable meanwhile.
            if (ev.kind == (uint8_t)Ev::Jump && run_.level == LEVEL_BRIDGE) {
                if (bridge_.addJump(ev.tick)) ++events_rx_;
                else clientSync(now);  // older than the history
            } else if (ev.kind == (uint8_t)Ev::Bridge && run_.level == LEVEL_BRIDGE) {
                if ((int32_t)(ev.tick + kBridgeLateTicks - bridge_.cur().tick) < 0) {
                    ++st_.late_events;  // would appear already half gone: resynchronise instead
                    clientSync(now);
                } else if (bridge_.addBridge(ev.tick)) {
                    ++events_rx_;
                } else {
                    clientSync(now);
                }
            } else if (ev.kind == (uint8_t)Ev::Hold && run_.level == LEVEL_SPLIT) {
                if (split_.addEdge(ev.tick, 0, ev.arg != 0)) ++events_rx_;
                else clientSync(now);  // older than the history
            }
            return;
        }
        default: return;
    }
}

// ---------------------------------------------------------------- tick

void Session::tick(uint32_t now) {
    now_ = now;
    if (phase_ == Phase::Discover) {
        if (disc_on_ && after(now, disc_until_)) disc_on_ = false;
        if (disc_on_ && after(now, disc_next_)) {
            disc_next_ = now + kDiscoverPeriodMs;
            sendTo(kBroadcast, Type::Discover, hello(), 0);
        }
        int k = 0;
        for (int i = 0; i < npeers_; ++i)
            if (now - peers_[i].seen <= kPeerExpireMs) peers_[k++] = peers_[i];
        npeers_ = k;
    } else if (phase_ == Phase::Inviting) {
        if (after(now, invite_until_)) {
            phase_ = Phase::Discover;
            reject_ = Reject::None;
            note(NoteKind::NoAnswer);
        } else if (after(now, invite_next_)) {
            invite_next_ = now + kInviteRetryMs;
            sendTo(invite_to_, Type::Invite, hello(), invite_session_);
        }
    } else if (phase_ == Phase::Invited) {
        if (after(now, invite_until_)) phase_ = Phase::Discover;
    }
    if (!inSession()) return;

    if (reply_pending_ && after(now, reply_next_)) {
        reply_next_ = now + kInviteRetryMs;
        InviteReply rp;
        rp.accept = 1;
        rp.hello = hello();
        sendTo(partner_, Type::InviteReply, rp, session_);
    }
    retransmit(now);

    // link supervision
    if (!link_lost_ && now - last_rx_ > kLinkLostMs) {
        link_lost_ = true;
        lost_since_ = now;
        ++st_.link_lost;
        note(NoteKind::LinkLost);
        if (host_) doPause(Why::Link, slot_, now);
        else frozen_ = true;
    }
    if (link_lost_ && !offline_ && now - lost_since_ > kGiveUpMs) {
        offline_ = true;
        note(NoteKind::PartnerOffline);
        if (phase_ != Phase::Lobby) {
            // A level already won stays won even if the partner vanished during its banner (review 44 L4).
            if (host_ && phase_ == Phase::RunEnd && (Outcome)hs_.outcome == Outcome::LevelClear) finishLevel(now);
            else if (host_ && (phase_ == Phase::Paused || phase_ == Phase::RunEnd))
                progress(resume_.level) = resume_.segment;
            phase_ = Phase::Lobby;
            phase_at_ = now;
            hs_.ready = 0;
            state_dirty_ = true;
        }
    }
    if (host_) hostTick(now);
    else clientTick(now);
}

uint32_t Session::gameTick(uint32_t now) const {
    const int32_t ms = runMs(now);
    return ms <= 0 ? 0 : (uint32_t)ms / kTickMs;
}

uint8_t Session::runner() const { return bridgeRunner(run_.segment, run_.first); }

void Session::initRunGame() {
    judge_.reset(run_.segment, run_.first, slot_);
    charge_ = replica_charge_ = run_.level == LEVEL_RELAY ? run_.base : 0;
    next_ball_ = replica_next_ = 0;
    results_ = 0;
    memset(pending_, -1, sizeof(pending_));
    memset(my_verdict_, -1, sizeof(my_verdict_));
    bridge_.reset(run_.segment, run_.level == LEVEL_BRIDGE ? (int32_t)run_.base * 100 : 0);
    split_.reset(run_.segment, run_.level == LEVEL_SPLIT ? run_.base : 0);
    my_hold_ = false;
    my_edge_tick_ = 0xffffffffu;
    horizon_ = confirmed_ = 0;
    have_pending_horizon_ = false;
    bridge_ids_ = events_rx_ = in_id_ = last_in_id_ = 0;
    last_jump_tick_ = 0xffffffffu;
    fb_ = Feedback();
    sync_sent_ = frozen_ = false;
    hash_ = relayHash(run_.epoch, run_.segment, run_.attempt, charge_, 0);
}

void Session::hashCommit() { hash_ = relayHash(run_.epoch, run_.segment, run_.attempt, charge_, next_ball_); }

uint32_t Session::stateHash() const {
    if (run_.level == LEVEL_RELAY)
        return host_ ? hash_ : relayHash(run_.epoch, run_.segment, run_.attempt, replica_charge_, replica_next_);
    const uint32_t at = host_ ? confirmed_ : hs_.confirmed;
    if (run_.level == LEVEL_SPLIT) {
        SplitState s;
        return split_.stateAt(at, &s) ? splitHash(s) : 0;
    }
    BridgeState s;
    return bridge_.stateAt(at, &s) ? bridgeHash(s) : 0;
}

int Session::committedResult(uint32_t ball) const {
    const uint32_t n = host_ ? next_ball_ : hs_.next_ball;
    if (ball >= n || n - ball > 8) return -1;
    return ((host_ ? results_ : hs_.results) >> (2 * (ball % 8))) & 3;
}

void Session::playTick(uint32_t now) {
    if (!run_.committed || (phase_ != Phase::Countdown && phase_ != Phase::Playing)) return;
    const int32_t rms = runMs(now);
    if (phase_ == Phase::Countdown) {
        if (rms < 0) return;
        phase_ = Phase::Playing;
        state_dirty_ = true;
    }
    if (link_lost_ || frozen_) return;
    const RelayCfg &rc = config().relay;
    if (run_.level == LEVEL_RELAY) {
        RelayJudge::Verdict v;
        // A key press reaches the session up to input_delay_ms_ after it happened: close windows that much later.
        while (phase_ == Phase::Playing && judge_.expire(rms - (int32_t)input_delay_ms_, resolved(), &v)) {
            fb_ = Feedback{v.ball, RES_MISS, 0, now};
            my_verdict_[v.ball % 8] = RES_MISS;
            if (host_) commitRelay(slot_, v.ball, RES_MISS, now);
            else clientInput(In::Catch, v.ball, (uint32_t)rms, RES_MISS);
        }
        if (phase_ != Phase::Playing) return;
        const uint32_t k = resolved();
        const int32_t due = relay::arrival(run_.segment, k) + rc.normal_ms + rc.late_ms;
        if (rms > due) {
            if (host_) {
                if (relay::catcher(run_.segment, run_.first, k) != slot_) doPause(Why::Sync, slot_, now);
            } else {
                clientSync(now);
            }
        }
        return;
    }
    const uint32_t tick = (uint32_t)(rms < 0 ? 0 : rms) / kTickMs;
    if (run_.level == LEVEL_SPLIT) {
        splitTick(tick, now);
        return;
    }
    // BRIDGE
    if (!bridge_.advanceTo(tick, kMaxCatchupTicks)) {
        ++st_.catchup_limit;  // this device fell too far behind to catch up safely
        localPause(Why::Sync, now);
        return;
    }
    if (!host_) return;
    const uint32_t delay_ticks = (input_delay_ms_ + kTickMs - 1) / kTickMs;
    const uint32_t settled = tick > delay_ticks ? tick - delay_ticks : 0;
    uint32_t conf = settled;
    if (runner() != slot_ && (int32_t)(horizon_ - conf) < 0) conf = horizon_;
    confirmed_ = conf;
    const BridgeState &c = bridge_.cur();
    if ((c.fell || c.done) && (int32_t)(c.end_tick - conf) <= 0) {
        if (c.fell) endRun(Outcome::Fall, now);
        else endRun(run_.segment + 1 >= kSegments ? Outcome::LevelClear : Outcome::SegClear, now);
        return;
    }
    if (tick - conf > config().bridge.max_lag_ticks) doPause(Why::Sync, slot_, now);
}

// ---------------------------------------------------------------- host

void Session::hostTick(uint32_t now) {
    switch (phase_) {
        case Phase::Lobby:
            if ((hs_.ready & 3) == 3 && !link_lost_) {
                // Only the host advances the itinerary, after BOTH players explicitly
                // ready in this lobby. A reconnect at a checkpoint never skips a level.
                if (journey_) {  // v4: the journey is chapter 1; once cleared it starts over
                    if (hs_.cleared & (1 << LEVEL_SPLIT)) {
                        hs_.cleared = 0;
                        hs_.progress[0] = hs_.progress[1] = 0;
                        split_progress_ = 0;
                        hs_.swap ^= 1;
                    }
                    hs_.level = LEVEL_SPLIT;
                }
                const uint8_t level = hs_.level % LEVEL_COUNT, seg = progress(level) % kSegments;
                level_t0_ = stime(now);
                hs_.ready = 0;
                startRun(level, seg, hs_.swap & 1, 0, level == LEVEL_RELAY ? relayCheckpoint(seg) : 0, Why::None,
                         kCountStartMs, now);
            }
            break;
        case Phase::Countdown:
        case Phase::Playing: playTick(now); break;
        case Phase::RunEnd: {
            const Outcome o = (Outcome)hs_.outcome;
            const uint32_t wait = o == Outcome::LevelClear ? kRunEndLevelMs
                                  : o == Outcome::SegClear ? kRunEndClearMs
                                                           : kRunEndMissMs;
            if (now - phase_at_ < wait || link_lost_) break;
            if (o == Outcome::LevelClear) {
                finishLevel(now);
            } else {
                startRun(resume_.level, resume_.segment, resume_.first, resume_.attempt, resume_.base, Why::None,
                         o == Outcome::SegClear ? kCountNextMs : kCountRetryMs, now);
            }
            break;
        }
        case Phase::LevelClear:
            if (now - phase_at_ >= kLevelClearShowMs) {
                phase_ = Phase::Lobby;
                phase_at_ = now;
                hs_.ready = 0;
                state_dirty_ = true;
            }
            break;
        case Phase::Paused:
            if (link_lost_) break;
            if (pauseWhy() == Why::Sync) hs_.ready = 3;  // no one has to press anything after a resync
            if ((hs_.ready & 3) == 3) {
                const Why why = pauseWhy();
                startRun(resume_.level, resume_.segment, resume_.first, resume_.attempt, resume_.base, why,
                         why == Why::Sync ? kCountSyncMs : kCountResumeMs, now);
            }
            break;
        default: break;
    }
    const bool active = phase_ >= Phase::Preparing && phase_ <= Phase::RunEnd;
    if (state_dirty_ || now - last_state_tx_ >= (active ? kStatePlayMs : kStateIdleMs)) sendState(now);
}

void Session::finishLevel(uint32_t now) {
    phase_ = Phase::LevelClear;
    phase_at_ = now;
    hs_.clear_ms = stime(now) - level_t0_;
    progress(run_.level) = 0;
    hs_.cleared |= (uint8_t)(1 << run_.level);
    ++hs_.clears;
    note(NoteKind::LevelClear, run_.level, (int32_t)hs_.clear_ms);
    state_dirty_ = true;
}

void Session::startRun(uint8_t level, uint8_t seg, uint8_t first, uint16_t attempt, int16_t base, Why reason,
                       uint32_t countdown_ms, uint32_t now) {
    ++epoch_;
    run_ = RunDesc();
    run_.epoch = epoch_;
    run_.level = level;
    run_.segment = seg;
    run_.first = first;
    run_.reason = reason;
    run_.attempt = attempt;
    run_.base = base;
    countdown_ms_ = countdown_ms;
    initRunGame();
    phase_ = Phase::Preparing;
    phase_at_ = now;
    run_ready_ = false;
    hs_.outcome = 0;
    hs_.level = level;
    progress(level) = seg;
    ++st_.runs;
    RunMsg m;
    m.epoch = epoch_, m.level = level, m.segment = seg, m.first = first, m.reason = (uint8_t)reason;
    m.attempt = attempt, m.base = base;
    sendReliable(Type::Prepare, m);
    state_dirty_ = true;
    note(NoteKind::RunStart, level << 8 | seg, attempt);
}

void Session::commitRun(uint32_t now) {
    run_.start = stime(now) + countdown_ms_;
    run_.committed = true;
    CommitMsg m;
    m.epoch = epoch_;
    m.start = run_.start;
    sendReliable(Type::Commit, m);
    phase_ = Phase::Countdown;
    phase_at_ = now;
    state_dirty_ = true;
}

void Session::commitRelay(uint8_t from, uint16_t ball, uint8_t result, uint32_t now) {
    if (phase_ != Phase::Playing || run_.level != LEVEL_RELAY) return;
    if (ball < next_ball_) {
        ++st_.dup_action;  // an action is settled once
        return;
    }
    if (relay::catcher(run_.segment, run_.first, ball) != from || result > RES_PERFECT) return;
    if (ball > next_ball_) {  // arrived ahead of the previous ball's result
        if (ball - next_ball_ < 8) pending_[ball % 8] = (int8_t)result;
        return;
    }
    const RelayCfg &rc = config().relay;
    for (;;) {
        ++st_.commits;
        results_ = (uint16_t)((results_ & ~(3u << (2 * (ball % 8)))) | ((uint32_t)result << (2 * (ball % 8))));
        if (result == RES_MISS) {
            hashCommit();
            endRun(Outcome::Miss, now);
            return;
        }
        charge_ = (int16_t)(charge_ + result);
        next_ball_ = (uint32_t)ball + 1;
        hashCommit();
        state_dirty_ = true;
        if (charge_ >= rc.cells) {
            endRun(Outcome::LevelClear, now);
            return;
        }
        if (charge_ >= rc.target[run_.segment]) {
            endRun(Outcome::SegClear, now);
            return;
        }
        ball = (uint16_t)next_ball_;
        if (pending_[ball % 8] < 0) return;
        result = (uint8_t)pending_[ball % 8];
        pending_[ball % 8] = -1;
    }
}

void Session::endRun(Outcome o, uint32_t now) {
    phase_ = Phase::RunEnd;
    phase_at_ = now;
    hs_.outcome = (uint8_t)o;
    resume_ = run_;
    resume_.committed = false;
    resume_.reason = Why::None;
    switch (o) {
        case Outcome::Miss:
            resume_.attempt = run_.attempt + 1;
            resume_.base = relayCheckpoint(run_.segment);
            break;
        case Outcome::Fall: {
            const BridgeState &c = bridge_.cur();
            resume_.attempt = run_.attempt + 1;
            resume_.base = (int16_t)(bridgeRestartX(run_.segment, c.x, c.fell_gap) / 100);
            break;
        }
        case Outcome::SegClear:
            resume_.segment = run_.segment + 1;
            resume_.attempt = 0;
            resume_.base = run_.level == LEVEL_RELAY ? charge_ : 0;
            break;
        default: break;
    }
    if (o != Outcome::LevelClear) progress(run_.level) = resume_.segment;
    state_dirty_ = true;
    note(NoteKind::RunEnd, (int32_t)o, run_.segment);
}

void Session::doPause(Why why, uint8_t by, uint32_t now) {
    if (phase_ == Phase::Paused) {
        if (why == Why::Link) {  // a link loss during a pause still needs both players again
            hs_.reason = (uint8_t)((uint8_t)Why::Link | (by << 4));
            hs_.ready = 0;
            state_dirty_ = true;
        }
        return;
    }
    if (phase_ < Phase::Preparing || phase_ > Phase::RunEnd) return;
    if (phase_ == Phase::RunEnd) {
        if ((Outcome)hs_.outcome == Outcome::LevelClear) return;  // finishing anyway
    } else if (phase_ == Phase::Playing) {
        resume_ = run_;
        resume_.committed = false;
        if (run_.level == LEVEL_RELAY) {
            resume_.base = charge_;  // keep every committed cell: no penalty for pausing
        } else if (run_.level == LEVEL_SPLIT) {
            SplitState s;  // both runners go on from their last flags
            if (!split_.stateAt(confirmed_, &s)) s = split_.cur();
            resume_.base = splitBase(run_.segment, s);
        } else {
            BridgeState s;
            if (!bridge_.stateAt(confirmed_, &s)) s = bridge_.cur();
            resume_.base = (int16_t)(bridgeRestartX(run_.segment, s.x, -1) / 100);
        }
    } else {
        resume_ = run_;
        resume_.committed = false;
    }
    ++epoch_;
    phase_ = Phase::Paused;
    phase_at_ = now;
    hs_.reason = (uint8_t)((uint8_t)why | (by << 4));
    hs_.ready = 0;
    hs_.outcome = 0;
    if (why == Why::Sync) {
        ++st_.sync_pauses;
        note(NoteKind::SyncPause, by);
    }
    state_dirty_ = true;
}

void Session::setReady(uint8_t slot, bool on, uint32_t now) {
    (void)now;
    const uint8_t bit = (uint8_t)(1 << (slot & 1));
    hs_.ready = on ? (uint8_t)(hs_.ready | bit) : (uint8_t)(hs_.ready & ~bit);
    state_dirty_ = true;
}

void Session::hostBridgeAction(uint32_t press, uint8_t from, uint32_t now) {
    if (phase_ != Phase::Playing || run_.level != LEVEL_BRIDGE) return;
    const uint32_t tick = gameTick(now);
    if ((int32_t)(tick - press) > (int32_t)kMaxInputAgeTicks) {
        // Too late to place where the builder meant it: a network delay must not turn
        // into the runner's fall, so resynchronise instead (review 44 F4).
        ++st_.too_old_inputs;
        doPause(Why::Sync, from, now);
        return;
    }
    // Pressing again does not extend a bridge or queue another one.
    const BridgeState &c = bridge_.cur();
    if (c.bphase != BR_IDLE) return;
    for (int i = 0; i < bridge_.bridges(); ++i)
        if ((int32_t)(bridge_.bridgeTick(i) - c.tick) >= 0) return;
    const uint32_t lead = config().bridge.lead_ms / kTickMs;
    uint32_t e = press + lead;
    if ((int32_t)(e - (tick + kBridgeMinLeadTicks)) < 0) e = tick + kBridgeMinLeadTicks;
    if (!bridge_.addBridge(e)) return;
    InputMsg ev;
    ev.kind = (uint8_t)Ev::Bridge;
    ev.epoch = epoch_;
    ev.id = ++bridge_ids_;
    ev.tick = e;
    sendReliable(Type::Event, ev);
    ++st_.commits;
    state_dirty_ = true;
}

void Session::hostInput(const InputMsg &in, uint32_t now) {
    const In kind = (In)in.kind;
    switch (kind) {
        case In::LobbyLevel:
            if (phase_ == Phase::Lobby) hs_.level = (hs_.level + 1) % LEVEL_COUNT, hs_.ready = 0, state_dirty_ = true;
            return;
        case In::LobbySwap:
            if (phase_ == Phase::Lobby) hs_.swap ^= 1, hs_.ready = 0, state_dirty_ = true;
            return;
        case In::LobbyReady:
            if (phase_ == Phase::Lobby) setReady(1, in.arg != 0, now);
            return;
        default: break;
    }
    if (in.epoch != epoch_) {
        ++st_.stale_epoch;  // sent before a pause, retry or reconnect
        return;
    }
    switch (kind) {
        case In::Pause: doPause(in.arg == (int16_t)Why::Alert ? Why::Alert : Why::User, 1, now); return;
        case In::PauseReady:
            if (phase_ == Phase::Paused) setReady(1, true, now);
            return;
        case In::SyncReq: doPause(Why::Sync, 1, now); return;
        case In::Catch: commitRelay(1, in.id, (uint8_t)(in.arg & 3), now); return;
        default: break;
    }
    if ((int16_t)(in.id - last_in_id_) <= 0) {
        ++st_.dup_action;
        return;
    }
    last_in_id_ = in.id;
    if (phase_ != Phase::Playing && phase_ != Phase::Countdown) return;
    if (kind == In::Hold && run_.level == LEVEL_SPLIT) {
        if (!split_.addEdge(in.tick, 1, in.arg != 0)) {
            ++st_.too_old_inputs;
            doPause(Why::Sync, 1, now);
        }
        return;
    }
    if (run_.level != LEVEL_BRIDGE) return;
    if (kind == In::Jump && runner() == 1) {
        if ((int32_t)(in.tick - horizon_) > 0) horizon_ = in.tick;
        if (!bridge_.addJump(in.tick)) {
            ++st_.too_old_inputs;
            doPause(Why::Sync, 1, now);
        }
    } else if (kind == In::BridgeReq && runner() == 0) {
        hostBridgeAction(in.tick, 1, now);
    }
}

void Session::fillState() {
    hs_.phase = phase_ == Phase::Preparing    ? WP_PREPARING
                : phase_ == Phase::Countdown  ? WP_COUNTDOWN
                : phase_ == Phase::Playing    ? WP_PLAYING
                : phase_ == Phase::RunEnd     ? WP_RUNEND
                : phase_ == Phase::Paused     ? WP_PAUSED
                : phase_ == Phase::LevelClear ? WP_LEVELCLEAR
                                              : WP_LOBBY;
    hs_.segment = run_.segment;
    hs_.first = run_.first;
    hs_.attempt = run_.attempt;
    hs_.base = run_.base;
    hs_.start = run_.start;
    hs_.charge = charge_;
    hs_.next_ball = (uint16_t)next_ball_;
    hs_.results = results_;
    hs_.nevents = (uint8_t)bridge_ids_;
    hs_.confirmed = confirmed_;
    hs_.hash = stateHash();
}

void Session::sendState(uint32_t now) {
    fillState();
    // A run being prepared is described by the PREPARE; send the run fields only once committed.
    StateMsg s = hs_;
    if (s.phase == WP_PREPARING) s.start = 0;
    sendTo(partner_, Type::State, s, session_);
    last_state_tx_ = now;
    state_dirty_ = false;
}

// ---------------------------------------------------------------- client

void Session::clientInput(In kind, uint16_t id, uint32_t tick, int16_t arg) {
    InputMsg in;
    in.kind = (uint8_t)kind;
    in.epoch = epoch_;
    in.id = id;
    in.tick = tick;
    in.arg = arg;
    sendReliable(Type::Input, in);
}

void Session::clientSync(uint32_t now) {
    (void)now;
    frozen_ = true;
    if (sync_sent_) return;
    sync_sent_ = true;
    ++st_.sync_pauses;
    note(NoteKind::SyncPause, slot_);
    clientInput(In::SyncReq, 0, 0, 0);
}

void Session::clientAdopt(uint16_t epoch, const RunDesc &d, uint32_t now) {
    (void)now;
    epoch_ = epoch;
    run_ = d;
    run_.epoch = epoch;
    initRunGame();
    phase_ = run_.committed ? Phase::Countdown : Phase::Preparing;
    ReadyMsg m;
    m.epoch = epoch;
    sendReliable(Type::Ready, m);
}

void Session::clientState(const Header &h, const StateMsg &s, uint32_t now) {
    if (have_hs_ && (int16_t)(h.seq - hs_seq_) <= 0) {
        ++st_.stale_state;
        return;
    }
    const uint8_t old_clears = hs_.clears;
    have_hs_ = true;
    hs_seq_ = h.seq;
    hs_ = s;
    const bool run_phase = s.phase == WP_PREPARING || s.phase == WP_COUNTDOWN || s.phase == WP_PLAYING ||
                           s.phase == WP_RUNEND;
    if (run_phase && s.phase != WP_PREPARING && (int16_t)(h.epoch - epoch_) >= 0 && run_.epoch != h.epoch) {
        // PREPARE/COMMIT still in flight: the snapshot carries the same run.
        RunDesc d;
        d.level = s.level, d.segment = s.segment, d.first = s.first, d.attempt = s.attempt, d.base = s.base;
        d.start = s.start;
        d.committed = true;
        clientAdopt(h.epoch, d, now);
    } else if ((int16_t)(h.epoch - epoch_) > 0) {
        epoch_ = h.epoch;
        frozen_ = false;
        sync_sent_ = false;
    } else if (h.epoch == epoch_ && run_.epoch == epoch_ && !run_.committed &&
               (s.phase == WP_COUNTDOWN || s.phase == WP_PLAYING)) {
        run_.start = s.start;
        run_.committed = true;
    }
    if (h.epoch == run_.epoch && run_.epoch == epoch_) {
        if (run_.level == LEVEL_RELAY) {
            const uint32_t n = s.next_ball;
            if (n > replica_next_ && n - replica_next_ <= 8) {
                for (uint32_t k = replica_next_; k < n; ++k) {
                    const int res = (s.results >> (2 * (k % 8))) & 3;
                    if (relay::catcher(run_.segment, run_.first, k) == slot_ && my_verdict_[k % 8] >= 0 &&
                        my_verdict_[k % 8] != res)
                        ++st_.result_mismatch;
                    replica_charge_ = (int16_t)(replica_charge_ + res);
                }
                replica_next_ = n;
            }
            if (replica_next_ == n) {
                ++st_.hash_checks;
                if (stateHash() != s.hash) ++st_.hash_mismatch;
            }
        } else if (!frozen_ && s.hash && s.nevents == (uint8_t)events_rx_) {  // same host events, not awaiting a resync
            if (run_.level == LEVEL_SPLIT) {
                SplitState b;
                if (split_.stateAt(s.confirmed, &b)) {
                    ++st_.hash_checks;
                    if (splitHash(b) != s.hash) ++st_.hash_mismatch;
                }
            } else {
                BridgeState b;
                if (bridge_.stateAt(s.confirmed, &b)) {
                    ++st_.hash_checks;
                    if (bridgeHash(b) != s.hash) ++st_.hash_mismatch;
                }
            }
        }
    }
    // Noted from the counter, so an outage over the whole LEVEL CLEAR display still reports it once.
    if (s.clears != old_clears) note(NoteKind::LevelClear, s.level, (int32_t)s.clear_ms);
    switch (s.phase) {
        case WP_LOBBY: phase_ = Phase::Lobby, frozen_ = false; break;
        case WP_PAUSED: phase_ = Phase::Paused, frozen_ = false; break;
        case WP_RUNEND: if (h.epoch == epoch_) phase_ = Phase::RunEnd; break;
        case WP_LEVELCLEAR: phase_ = Phase::LevelClear; break;
        case WP_PREPARING:
            if (h.epoch == epoch_ && run_.epoch == epoch_ && !run_.committed) phase_ = Phase::Preparing;
            break;
        default:
            if (h.epoch == epoch_ && run_.committed && phase_ != Phase::Playing) phase_ = Phase::Countdown;
            break;
    }
}

void Session::clientTick(uint32_t now) {
    const bool playing = phase_ == Phase::Playing || phase_ == Phase::Countdown;
    const uint32_t period = !clock_ok_ ? kSyncPingMs : playing ? kPlayPingMs : kHeartbeatMs;
    if (now - last_hb_ >= period) {
        last_hb_ = now;
        Ping p;
        p.t0 = now;
        const uint32_t t = gameTick(now);
        const uint32_t delay_ticks = (input_delay_ms_ + kTickMs - 1) / kTickMs;
        // A frozen client (link loss, resync, pause request) cannot press: never let its
        // horizon confirm ticks it did not play (review 44 F2). 0 keeps the host's old value.
        p.horizon = playing && run_.committed && !frozen_ && !link_lost_ && t > delay_ticks ? t - delay_ticks : 0;
        p.rel_upto = out_last_rel_;
        sendTo(partner_, Type::Ping, p, session_);
    }
    if (phase_ == Phase::Countdown || phase_ == Phase::Playing) playTick(now);
}

// ---------------------------------------------------------------- input

void Session::lobbyLevel(uint32_t now) {
    now_ = now;
    if (phase_ != Phase::Lobby) return;
    if (host_) hs_.level = (hs_.level + 1) % LEVEL_COUNT, hs_.ready = 0, state_dirty_ = true;
    else clientInput(In::LobbyLevel, 0, 0, 0);
}

void Session::lobbySwap(uint32_t now) {
    now_ = now;
    if (phase_ != Phase::Lobby) return;
    if (host_) hs_.swap ^= 1, hs_.ready = 0, state_dirty_ = true;
    else clientInput(In::LobbySwap, 0, 0, 0);
}

void Session::lobbyReady(uint32_t now) {
    now_ = now;
    if (phase_ != Phase::Lobby || link_lost_) return;
    const bool on = !(hs_.ready & (1 << slot_));
    if (host_) setReady(0, on, now);
    else if (clock_ok_) clientInput(In::LobbyReady, 0, 0, on);  // cannot start before the clock is known
}

void Session::actionDown(uint32_t edge, uint32_t now) {
    now_ = now;
    if (phase_ == Phase::Paused) {
        if (link_lost_) return;
        if (host_) setReady(0, true, now);
        else clientInput(In::PauseReady, 0, 0, 1);
        return;
    }
    if (run_.level == LEVEL_SPLIT) {
        splitKey(true, edge, now);
        return;
    }
    if (phase_ != Phase::Playing || !run_.committed || link_lost_ || frozen_) return;
    const int32_t rms = (int32_t)(edge + (uint32_t)off_ - run_.start);
    if (rms < 0) return;
    last_press_ = now;
    if (run_.level == LEVEL_RELAY) {
        RelayJudge::Verdict v;
        while (judge_.expire(rms, resolved(), &v)) {  // a late frame: settle windows that ended first
            fb_ = Feedback{v.ball, RES_MISS, 0, now};
            my_verdict_[v.ball % 8] = RES_MISS;
            if (host_) commitRelay(slot_, v.ball, RES_MISS, now);
            else clientInput(In::Catch, v.ball, (uint32_t)rms, RES_MISS);
            if (phase_ != Phase::Playing) return;
        }
        if (judge_.down(rms, resolved(), &v)) {
            fb_ = Feedback{v.ball, v.result, v.dt, now};
            my_verdict_[v.ball % 8] = (int8_t)v.result;
            if (host_) commitRelay(slot_, v.ball, v.result, now);
            else clientInput(In::Catch, v.ball, (uint32_t)rms, (int16_t)(v.dt * 4 + v.result));
        }
        return;
    }
    const uint32_t t = (uint32_t)rms / kTickMs;
    if (runner() == slot_) {
        if (bridge_.hasJump(t)) return;  // the same tick: one action
        if (last_jump_tick_ != 0xffffffffu && (int32_t)(t - last_jump_tick_) < (int32_t)kMinJumpGapTicks &&
            (int32_t)(t - last_jump_tick_) > -(int32_t)kMinJumpGapTicks)
            return;  // mashing: presses within 100 ms are one press
        last_jump_tick_ = t;
        if (!bridge_.addJump(t)) {
            ++st_.too_old_inputs;
            localPause(Why::Sync, now);
        } else if (!host_) {
            clientInput(In::Jump, ++in_id_, t, 0);
        } else {
            InputMsg ev;  // the partner's sim needs the host runner's jumps too
            ev.kind = (uint8_t)Ev::Jump;
            ev.epoch = epoch_;
            ev.id = ++bridge_ids_;
            ev.tick = t;
            sendReliable(Type::Event, ev);
            state_dirty_ = true;
        }
    } else {
        fb_ = Feedback{0, 0, 0, now};
        if (host_) hostBridgeAction(t, slot_, now);
        else clientInput(In::BridgeReq, ++in_id_, t, 0);
    }
}

void Session::actionUp(uint32_t edge, uint32_t now) {
    now_ = now;  // RELAY and BRIDGE act on the down edge only
    if (run_.level == LEVEL_SPLIT) splitKey(false, edge, now);
}

// ---------------------------------------------------------------- split

uint8_t &Session::progress(uint8_t level) { return level == LEVEL_SPLIT ? split_progress_ : hs_.progress[level & 1]; }

// A key edge of this device's player takes effect lead_ticks after it happened (never in the
// local past, strictly after the previous one), so a hold lasts exactly as long on both boards.
void Session::splitKey(bool down, uint32_t edge, uint32_t now) {
    if ((phase_ != Phase::Playing && phase_ != Phase::Countdown) || !run_.committed || link_lost_ || frozen_) return;
    if (down == my_hold_) return;
    const int32_t rms = (int32_t)(edge + (uint32_t)off_ - run_.start);
    uint32_t t = (rms < 0 ? 0u : (uint32_t)rms / kTickMs) + config().split.lead_ticks;
    const uint32_t cur = split_.cur().tick;
    if ((int32_t)(t - cur) < 0) t = cur;
    if (my_edge_tick_ != 0xffffffffu && (int32_t)(t - my_edge_tick_) <= 0) t = my_edge_tick_ + 1;
    if (!split_.addEdge(t, slot_, down)) {
        ++st_.too_old_inputs;
        localPause(Why::Sync, now);
        return;
    }
    my_hold_ = down;
    my_edge_tick_ = t;
    if (down) last_press_ = now;
    bool sent;
    if (host_) {
        InputMsg ev;
        ev.kind = (uint8_t)Ev::Hold;
        ev.epoch = epoch_;
        ev.id = ++bridge_ids_;
        ev.tick = t;
        ev.arg = down ? 1 : 0;
        sent = sendReliable(Type::Event, ev);
        state_dirty_ = true;
    } else {
        InputMsg in;
        in.kind = (uint8_t)In::Hold;
        in.epoch = epoch_;
        in.id = ++in_id_;
        in.tick = t;
        in.arg = down ? 1 : 0;
        sent = sendReliable(Type::Input, in);
    }
    if (!sent) localPause(Why::Sync, now);  // the partner would never learn this edge
}

void Session::splitTick(uint32_t tick, uint32_t now) {
    if (!split_.advanceTo(tick, kMaxCatchupTicks)) {
        ++st_.catchup_limit;  // this device fell too far behind to catch up safely
        localPause(Why::Sync, now);
        return;
    }
    if (!host_) return;
    // Every edge takes effect lead ticks after it happened: the host's own edges are all known up
    // to now - delay + lead, the client's up to its horizon + lead (all sent and delivered).
    const SplitCfg &sc = config().split;
    const uint32_t delay_ticks = (input_delay_ms_ + kTickMs - 1) / kTickMs;
    uint32_t conf = tick + sc.lead_ticks > delay_ticks ? tick + sc.lead_ticks - delay_ticks : 0;
    if ((int32_t)(conf - tick) > 0) conf = tick;
    if ((int32_t)(horizon_ + sc.lead_ticks - conf) < 0) conf = horizon_ + sc.lead_ticks;
    confirmed_ = conf;
    const SplitState &c = split_.cur();
    if (c.done && (int32_t)(c.end_tick - conf) <= 0) {
        endRun(run_.segment + 1 >= kSegments ? Outcome::LevelClear : Outcome::SegClear, now);
        return;
    }
    if (tick - conf > sc.max_lag_ticks) doPause(Why::Sync, slot_, now);
}

void Session::pauseKey(uint32_t now) {
    now_ = now;
    if (phase_ == Phase::Paused) {
        actionDown(now, now);
        return;
    }
    if (phase_ < Phase::Preparing || phase_ > Phase::RunEnd) return;
    if (host_) {
        doPause(Why::User, slot_, now);
    } else {
        frozen_ = true;
        clientInput(In::Pause, 0, 0, (int16_t)Why::User);
    }
}

void Session::localPause(Why why, uint32_t now) {
    now_ = now;
    if (phase_ < Phase::Preparing || phase_ > Phase::RunEnd) return;
    if (host_) {
        doPause(why, slot_, now);
    } else if (why == Why::Sync) {
        clientSync(now);
    } else {
        frozen_ = true;
        clientInput(In::Pause, 0, 0, (int16_t)why);
    }
}

}  // namespace coop
