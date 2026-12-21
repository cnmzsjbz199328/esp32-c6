// SOURCES: DeskOS/src/core/coop/coop_session.cpp DeskOS/src/core/coop/coop_game.cpp DeskOS/src/core/coop/coop_config.cpp DeskOS/src/core/coop/coop_wire.cpp DeskOS/src/core/coop/coop_bot.cpp
// Star Relay: two (or three) Session instances on a simulated radio with
// independent wrapping clocks, loss, duplicates, reordering delays and
// outages. This is E1 evidence of the shared logic only: it is not ESP-NOW
// and not a two-device test (Desk/docs/43_COOP_EVIDENCE.md).
#include <stdio.h>
#include <string.h>

#include <functional>
#include <vector>

#include "../../DeskOS/src/core/coop/coop_bot.h"
#include "../../DeskOS/src/core/coop/coop_session.h"
#include "test_util.h"

using namespace coop;
using Bytes = std::vector<uint8_t>;

namespace {

struct Rng {
    uint32_t s;
    uint32_t next() {
        s ^= s << 13, s ^= s >> 17, s ^= s << 5;
        return s;
    }
    double uni() { return (next() & 0xffffff) / 16777216.0; }
    int range(int lo, int hi) { return hi <= lo ? lo : lo + (int)(next() % (uint32_t)(hi - lo + 1)); }
};

struct World;

struct Dev : Transport {
    World *w = nullptr;
    int idx = 0;
    Mac mac{};
    uint32_t base = 0;
    Session s;
    Bot bot;
    bool use_bot = true, paused = false;  // paused: no ticks/delivery (a stalled device)
    int clears = 0;
    std::vector<Note> notes;  // everything the session reported, in order
    bool noted(NoteKind k) const {
        for (const Note &n : notes)
            if (n.kind == k) return true;
        return false;
    }
    void send(const Mac &dst, const uint8_t *d, size_t n) override;
};

struct Pkt {
    int to;
    Mac from;
    Bytes d;
    uint64_t due, order;
};

struct World {
    uint64_t t = 0, order = 0;
    std::vector<Dev *> devs;
    std::vector<Pkt> q;
    Rng rng{0x1234567};
    double loss = 0, dup = 0;
    int dmin = 1, dmax = 4;
    bool down = false;
    std::function<bool(int from, int to, const Bytes &)> drop;  // custom filter
    std::function<void(int from, int to, const Bytes &)> tap;   // sees every sent packet
    std::function<int(int from, int to, const Bytes &)> extra;  // extra delivery delay (ms)
    uint32_t sent = 0, lost = 0, duped = 0;

    ~World() {
        for (Dev *d : devs) delete d;
    }
    Dev &add(const uint8_t m5, uint32_t base, uint32_t seed) {
        Dev *d = new Dev();
        d->w = this;
        d->idx = (int)devs.size();
        d->mac = Mac{{0x02, 0x00, 0x00, 0x00, 0x10, m5}};
        d->base = base;
        char fw[14];
        snprintf(fw, sizeof(fw), "test-%u", m5);
        d->s.begin(d->mac, seed * 2654435761u + m5, fw, d, base);
        Bot::Skill sk;
        d->bot.begin(seed * 7919u + m5, sk);
        devs.push_back(d);
        return *d;
    }
    uint32_t local(const Dev &d) const { return d.base + (uint32_t)t; }
    void enqueue(int from, int to, const uint8_t *data, size_t n) {
        Bytes b(data, data + n);
        ++sent;
        if (tap) tap(from, to, b);
        if (down || (drop && drop(from, to, b)) || rng.uni() < loss) {
            ++lost;
            return;
        }
        const int copies = rng.uni() < dup ? 2 : 1;
        duped += copies - 1;
        const int more = extra ? extra(from, to, b) : 0;
        for (int c = 0; c < copies; ++c)
            q.push_back(Pkt{to, devs[from]->mac, b, t + (uint64_t)rng.range(dmin, dmax) + (uint64_t)more, order++});
    }
    void step(int ms = 1) {
        for (int i = 0; i < ms; ++i) {
            ++t;
            // deliver due packets in due order
            for (;;) {
                int best = -1;
                for (int k = 0; k < (int)q.size(); ++k)
                    if (q[k].due <= t && !devs[q[k].to]->paused &&
                        (best < 0 || q[k].due < q[best].due || (q[k].due == q[best].due && q[k].order < q[best].order)))
                        best = k;
                if (best < 0) break;
                Pkt p = q[best];
                q.erase(q.begin() + best);
                Dev &d = *devs[p.to];
                d.s.onPacket(p.from, p.d.data(), p.d.size(), local(d));
            }
            for (Dev *d : devs) {
                if (d->paused) continue;
                const uint32_t now = local(*d);
                if (d->use_bot) d->bot.tick(d->s, now);
                d->s.tick(now);
                Note n;
                while (d->s.popNote(&n)) {
                    d->notes.push_back(n);
                    if (n.kind == NoteKind::LevelClear) ++d->clears;
                }
            }
        }
    }
    // Steps until cond() or the timeout (ms); returns whether cond() became true.
    bool until(const std::function<bool()> &cond, uint32_t timeout_ms, int stepms = 1) {
        const uint64_t end = t + timeout_ms;
        while (t < end) {
            if (cond()) return true;
            step(stepms);
        }
        return cond();
    }
};

void Dev::send(const Mac &dst, const uint8_t *d, size_t n) {
    for (Dev *o : w->devs)
        if (o != this && (dst == kBroadcast || dst == o->mac)) w->enqueue(idx, o->idx, d, n);
}

bool connect(World &w, Dev &a, Dev &b) {
    a.s.startDiscovery(w.local(a));
    b.s.startDiscovery(w.local(b));
    if (!w.until([&] {
            for (int i = 0; i < a.s.peerCount(); ++i)
                if (a.s.peer(i).mac == b.mac) return true;
            return false;
        }, 3000))
        return false;
    a.s.invite(b.mac, w.local(a));
    return w.until([&] { return a.s.inSession() && b.s.inSession() && b.s.clockOk(); }, 3000);
}

// Selects level/swap in the lobby (from either side), lets the bots ready.
void setup(World &w, Dev &by, int level, int swap) {
    for (int i = 0; i < 4 && by.s.hostState().level != level; ++i) {
        by.s.lobbyLevel(w.local(by));
        w.step(30);
    }
    for (int i = 0; i < 4 && by.s.hostState().swap != swap; ++i) {
        by.s.lobbySwap(w.local(by));
        w.step(30);
    }
}

Dev &hostOf(Dev &a, Dev &b) { return a.s.isHost() ? a : b; }

void checkConsistent(Dev &a, Dev &b, const char *what) {
    CHECK_MSG(a.s.stats().hash_mismatch == 0 && b.s.stats().hash_mismatch == 0, what);
    CHECK_MSG(a.s.stats().result_mismatch == 0 && b.s.stats().result_mismatch == 0, what);
}

// ---------------------------------------------------------------- handshake

void testHandshake() {
    World w;
    Dev &a = w.add(0x01, 0x00001000, 1), &b = w.add(0x02, 0x80000000, 1);
    a.use_bot = b.use_bot = false;
    a.s.startDiscovery(w.local(a));
    b.s.startDiscovery(w.local(b));
    CHECK(w.until([&] { return a.s.peerCount() == 1 && b.s.peerCount() == 1; }, 1500));
    CHECK(a.s.peer(0).why == Reject::None);
    char code[5];
    macCode(b.mac, code);
    CHECK(!strcmp(code, "1002"));
    CHECK(b.s.invite(a.mac, w.local(b)));  // the client-to-be invites: roles still follow the MAC order
    CHECK(w.until([&] { return a.s.phase() == Phase::Invited; }, 500));
    CHECK(a.s.inviter() == b.mac);
    a.s.answerInvite(true, w.local(a));
    CHECK(w.until([&] { return a.s.inSession() && b.s.inSession(); }, 1000));
    CHECK(a.s.isHost() && !b.s.isHost());
    CHECK_EQ(a.s.session(), b.s.session());
    CHECK(w.until([&] { return b.s.clockOk(); }, 1000));
    w.step(1000);
    const int32_t skew = (int32_t)(b.s.stime(w.local(b)) - a.s.stime(w.local(a)));
    CHECK_MSG(skew >= -5 && skew <= 5, "session clocks agree within 5 ms");
    CHECK(a.noted(NoteKind::PairConfirmed) && b.noted(NoteKind::PairConfirmed));
    CHECK(a.s.phase() == Phase::Lobby && b.s.phase() == Phase::Lobby);
    // exit notifies the partner
    b.s.leave(ByeReason::Exit, w.local(b));
    CHECK(w.until([&] { return a.s.phase() == Phase::Ended; }, 500));
    CHECK(a.s.endWhy() == End::PartnerLeft);
}

void testRejectAndBusy() {
    World w;
    Dev &a = w.add(0x01, 7, 2), &b = w.add(0x02, 9, 2), &c = w.add(0x03, 11, 2);
    a.use_bot = b.use_bot = c.use_bot = false;
    for (Dev *d : {&a, &b, &c}) d->s.startDiscovery(w.local(*d));
    CHECK(w.until([&] { return a.s.peerCount() == 2; }, 1500));
    a.s.invite(b.mac, w.local(a));
    CHECK(w.until([&] { return b.s.phase() == Phase::Invited; }, 500));
    b.s.answerInvite(false, w.local(b));
    CHECK(w.until([&] { return a.s.phase() == Phase::Discover; }, 500));
    CHECK(a.s.rejectWhy() == Reject::Declined);
    // a and b pair; c's invitation to a is refused as busy
    a.s.invite(b.mac, w.local(a));
    CHECK(w.until([&] { return b.s.phase() == Phase::Invited; }, 500));
    b.s.answerInvite(true, w.local(b));
    CHECK(w.until([&] { return a.s.inSession(); }, 500));
    w.step(1200);  // c's peer list keeps a only while a still broadcasts: invite immediately after it was seen
    c.s.startDiscovery(w.local(c));
    a.s.reset();  // not needed by the protocol; makes a discoverable again for c's list
    CHECK(!a.s.inSession());
    // Re-pair a with b, then let c invite a (busy).
    a.s.startDiscovery(w.local(a));
    b.s.reset();
    b.s.startDiscovery(w.local(b));
    CHECK(w.until([&] { return c.s.peerCount() >= 1 && a.s.peerCount() >= 1; }, 1500));
    a.s.invite(b.mac, w.local(a));
    CHECK(w.until([&] { return b.s.phase() == Phase::Invited; }, 500));
    b.s.answerInvite(true, w.local(b));
    CHECK(w.until([&] { return a.s.inSession() && b.s.inSession(); }, 500));
    bool seen = false;
    for (int i = 0; i < c.s.peerCount(); ++i) seen |= c.s.peer(i).mac == a.mac;
    CHECK(seen);
    CHECK(c.s.invite(a.mac, w.local(c)));
    CHECK(w.until([&] { return c.s.phase() == Phase::Discover; }, 500));
    CHECK(c.s.rejectWhy() == Reject::Busy);
    CHECK(a.s.inSession() && b.s.inSession());
    // An invitation nobody answers times out.
    c.s.startDiscovery(w.local(c));
    Dev &d = w.add(0x04, 13, 2);
    d.use_bot = false;
    d.s.startDiscovery(w.local(d));
    CHECK(w.until([&] {
        for (int i = 0; i < c.s.peerCount(); ++i)
            if (c.s.peer(i).mac == d.mac) return true;
        return false;
    }, 1500));
    w.drop = [&](int from, int to, const Bytes &) { return from == d.idx || to == d.idx; };
    CHECK(c.s.invite(d.mac, w.local(c)));
    w.step(11000);
    CHECK(c.s.phase() == Phase::Inviting);
    w.step(1500);
    CHECK(c.s.phase() == Phase::Discover);
    CHECK(c.noted(NoteKind::NoAnswer));
}

void testSimultaneous() {
    World w;
    Dev &a = w.add(0x05, 100, 3), &b = w.add(0x04, 200, 3);  // b has the lower MAC: b hosts
    a.use_bot = b.use_bot = false;
    a.s.startDiscovery(w.local(a));
    b.s.startDiscovery(w.local(b));
    CHECK(w.until([&] { return a.s.peerCount() && b.s.peerCount(); }, 1500));
    a.s.invite(b.mac, w.local(a));
    b.s.invite(a.mac, w.local(b));
    CHECK(w.until([&] { return a.s.inSession() && b.s.inSession(); }, 1000));
    CHECK_EQ(a.s.session(), b.s.session());
    CHECK(b.s.isHost() && !a.s.isHost());
}

void testMismatch() {
    World w;
    Dev &a = w.add(0x01, 1, 4), &b = w.add(0x02, 2, 4);
    a.use_bot = b.use_bot = false;
    Hello other;
    other.config_ver = kConfigVersion;
    other.config_hash = configHash() ^ 1;  // e.g. tuned parameters on one side only
    other.caps = kCapsRequired;
    b.s.setHello(other);
    a.s.startDiscovery(w.local(a));
    b.s.startDiscovery(w.local(b));
    CHECK(w.until([&] { return a.s.peerCount() == 1 && b.s.peerCount() == 1; }, 1500));
    CHECK(a.s.peer(0).why == Reject::Config);
    CHECK(!a.s.invite(b.mac, w.local(a)));  // refused locally with a reason
    // A device that invites anyway gets an explicit refusal.
    Bytes reply;
    w.tap = [&](int from, int, const Bytes &p) {
        if (from == a.idx && p.size() > 4 && p[4] == (uint8_t)Type::InviteReply) reply = p;
    };
    uint8_t buf[kMaxPacket];
    Header h;
    h.type = Type::Invite;
    h.session = 0x5555;
    const size_t n = buildPacket(buf, sizeof(buf), h, &other);
    a.s.onPacket(b.mac, buf, n, w.local(a));
    CHECK(reply.size() == kHeaderLen + InviteReply::kSize);
    if (reply.size() == kHeaderLen + InviteReply::kSize) {
        Reader r(reply.data() + kHeaderLen, InviteReply::kSize);
        InviteReply rp;
        rp.get(r);
        CHECK(!rp.accept && rp.reason == Reject::Config);
    }
    CHECK(a.s.phase() == Phase::Discover);
    // A different protocol major: decode error counted, inviter told "version".
    reply.clear();
    buf[2] = 2;
    a.s.onPacket(b.mac, buf, n, w.local(a));
    CHECK_EQ(a.s.stats().decode_err[(int)Decode::BadVersion], 1);
    CHECK(reply.size() == kHeaderLen + InviteReply::kSize && reply[kHeaderLen + 1] == (uint8_t)Reject::Version);
    // Garbage and foreign packets change nothing.
    const uint8_t junk[5] = {1, 2, 3, 4, 5};
    a.s.onPacket(b.mac, junk, sizeof(junk), w.local(a));
    CHECK_EQ(a.s.stats().decode_err[(int)Decode::Short], 1);
    CHECK(a.s.phase() == Phase::Discover);
}

// ---------------------------------------------------------------- games

struct GameResult {
    bool cleared = false;
    uint32_t clear_ms = 0, sim_ms = 0;
};

GameResult playLevel(World &w, Dev &a, Dev &b, int level, int swap, uint32_t timeout_ms, int stepms = 2) {
    GameResult r;
    const int ca = a.clears, cb = b.clears;
    setup(w, a, level, swap);
    const uint64_t t0 = w.t;
    r.cleared = w.until([&] { return a.clears > ca && b.clears > cb; }, timeout_ms, stepms);
    r.sim_ms = (uint32_t)(w.t - t0);
    r.clear_ms = hostOf(a, b).s.clearMs();
    // back in the lobby (both)
    w.until([&] { return a.s.phase() == Phase::Lobby && b.s.phase() == Phase::Lobby; }, 6000, stepms);
    CHECK_MSG(a.clears - ca <= 1 && b.clears - cb <= 1, "a level is settled once");
    return r;
}

void testFullGames() {
    for (int level = 0; level < LEVEL_COUNT; ++level)
        for (int swap = 0; swap < 2; ++swap) {
            World w;
            Dev &a = w.add(0x01, 0xFFFFF000, 10 + level * 2 + swap), &b = w.add(0x02, 0x7FFFFFF0, 20 + level);
            CHECK(connect(w, a, b));
            Bot::Skill sk;
            sk.jitter_ms = 120;  // a mix of perfect and normal catches
            a.bot.skill() = sk;
            b.bot.skill() = sk;
            const uint32_t stats_runs = hostOf(a, b).s.stats().runs;
            const GameResult g = playLevel(w, a, b, level, swap, 120000);
            char msg[48];
            snprintf(msg, sizeof(msg), "level %d swap %d", level, swap);
            CHECK_MSG(g.cleared, msg);
            printf("%s: clear %u ms (sim %u ms), runs %u, hash checks %u/%u, clocks wrap\n", msg, (unsigned)g.clear_ms,
                   (unsigned)g.sim_ms, (unsigned)(hostOf(a, b).s.stats().runs - stats_runs),
                   (unsigned)a.s.stats().hash_checks, (unsigned)b.s.stats().hash_checks);
            CHECK(g.clear_ms >= 10000 && g.clear_ms <= 60000);
            CHECK((a.s.isHost() ? b : a).s.stats().hash_checks > 0);
            checkConsistent(a, b, msg);
            CHECK_EQ(a.s.stats().sync_pauses + b.s.stats().sync_pauses, 0);
            CHECK(hostOf(a, b).s.hostState().cleared & (1 << level));
        }
}

// Product itinerary: one player's continue never starts the other player's level.
void testJourney() {
    World w;
    Dev &a = w.add(1, 0xFFFFF000, 71), &b = w.add(2, 0x7FFFFFF0, 72);
    CHECK(connect(w, a, b));
    a.s.setJourney(true);
    b.s.setJourney(true);
    a.bot.skill().auto_lobby = b.bot.skill().auto_lobby = false;
    for (int round = 0; round < 3; ++round) {  // v4: chapter 1 each time, the start swaps after a clear
        a.use_bot = b.use_bot = false;
        CHECK_EQ((int)a.s.phase(), (int)Phase::Lobby);
        const uint16_t epoch = a.s.epoch();
        a.s.lobbyReady(w.local(a));
        w.step(750);
        CHECK_EQ((int)a.s.phase(), (int)Phase::Lobby);
        CHECK_EQ(a.s.epoch(), epoch);
        b.s.lobbyReady(w.local(b));
        CHECK(w.until([&] { return a.s.phase() == Phase::Playing && b.s.phase() == Phase::Playing; }, 6000));
        CHECK_EQ(a.s.run().level, LEVEL_SPLIT);
        CHECK_EQ(b.s.run().level, LEVEL_SPLIT);
        CHECK_EQ(a.s.run().segment, 0);  // from the prologue
        CHECK_EQ(a.s.run().first, round % 2);
        CHECK_EQ(a.s.run().first, b.s.run().first);
        a.use_bot = b.use_bot = true;
        const int clears = a.clears;
        CHECK(w.until([&] { return a.clears > clears && b.clears > clears; }, 100000, 2));
        CHECK(w.until([&] { return a.s.phase() == Phase::Lobby && b.s.phase() == Phase::Lobby; }, 6000));
        checkConsistent(a, b, "journey");
        CHECK_EQ(a.s.stats().hash_mismatch + b.s.stats().hash_mismatch, 0);
    }
}

void testRetry() {
    // RELAY: the client misses one ball, the run restarts from the checkpoint within 2 s.
    World w;
    Dev &a = w.add(0x01, 5, 30), &b = w.add(0x02, 6, 30);
    CHECK(connect(w, a, b));
    setup(w, a, LEVEL_RELAY, 0);
    b.bot.skill().miss_permille = 1000;
    CHECK(w.until([&] { return a.s.phase() == Phase::RunEnd && a.s.lastOutcome() == Outcome::Miss; }, 15000));
    const uint64_t miss_at = w.t;
    CHECK_EQ(a.s.charge(), a.s.run().base + 2);  // a's perfect catch counted (bots aim at +-50 ms)
    b.bot.skill().miss_permille = 0;
    CHECK(w.until([&] { return a.s.phase() == Phase::Playing; }, 3000));
    const uint32_t wait = (uint32_t)(w.t - miss_at);
    printf("relay retry: playing again %u ms after the miss was committed\n", (unsigned)wait);
    CHECK(wait <= 2000);
    CHECK_EQ(a.s.run().attempt, 1);
    const uint8_t seg = a.s.run().segment;
    CHECK_EQ(a.s.run().base, seg ? config().relay.target[seg - 1] : 0);  // back to the segment checkpoint
    CHECK(w.until([&] { return a.clears && b.clears; }, 60000, 2));
    checkConsistent(a, b, "relay retry");

    // BRIDGE: the builder skips a bridge, the runner falls, the retry starts before that gap.
    World w2;
    Dev &c = w2.add(0x01, 5, 31), &d = w2.add(0x02, 6, 31);
    CHECK(connect(w2, c, d));
    setup(w2, c, LEVEL_BRIDGE, 0);  // c (host, slot 0) runs segments 1-2, d builds
    d.bot.skill().miss_permille = 1000;
    CHECK(w2.until([&] { return c.s.phase() == Phase::RunEnd && c.s.lastOutcome() == Outcome::Fall; }, 20000, 2));
    const uint64_t fall_at = w2.t;
    d.bot.skill().miss_permille = 0;
    CHECK(w2.until([&] { return c.s.phase() == Phase::Playing; }, 3000));
    printf("bridge retry: playing again %u ms after the fall, restart x=%d px\n", (unsigned)(w2.t - fall_at),
           (int)c.s.run().base);
    CHECK(w2.t - fall_at <= 2000);
    const Gap &g = config().bridge.seg[0].gaps[1];
    CHECK(c.s.run().base < g.x && c.s.run().base > 0);
    CHECK(w2.until([&] { return c.clears && d.clears; }, 90000, 2));
    checkConsistent(c, d, "bridge retry");
}

void testPause() {
    World w;
    Dev &a = w.add(0x01, 1000, 40), &b = w.add(0x02, 2000, 40);
    CHECK(connect(w, a, b));
    setup(w, a, LEVEL_RELAY, 1);
    CHECK(w.until([&] { return a.s.phase() == Phase::Playing && a.s.charge() >= 3; }, 20000));
    w.until([&] { return a.s.phase() == Phase::Playing && b.s.phase() == Phase::Playing; }, 5000);
    const int16_t before = a.s.charge();
    b.s.pauseKey(w.local(b));  // the client asks
    CHECK(w.until([&] { return a.s.phase() == Phase::Paused && b.s.phase() == Phase::Paused; }, 500));
    CHECK(a.s.pauseWhy() == Why::User && a.s.pausedBy() == 1);
    a.use_bot = b.use_bot = false;
    w.step(5000);  // a long pause costs nothing
    CHECK(a.s.phase() == Phase::Paused);
    CHECK_EQ(a.s.charge(), before);
    a.s.actionDown(w.local(a), w.local(a));  // ready (A)
    w.step(200);
    CHECK(a.s.phase() == Phase::Paused);     // one player is not enough
    b.s.pauseKey(w.local(b));                // B click = ready to continue
    CHECK(w.until([&] { return a.s.phase() == Phase::Countdown; }, 500));
    CHECK_EQ(a.s.run().base, before);        // resumes with every committed cell
    a.use_bot = b.use_bot = true;
    // An alert overlay on the host pauses both too.
    CHECK(w.until([&] { return a.s.phase() == Phase::Playing; }, 4000));
    a.s.localPause(Why::Alert, w.local(a));
    CHECK(w.until([&] { return b.s.phase() == Phase::Paused; }, 500));
    CHECK(b.s.pauseWhy() == Why::Alert);
    CHECK(w.until([&] { return a.clears && b.clears; }, 60000, 2));
    checkConsistent(a, b, "pause");
}

void testLinkLoss() {
    World w;
    Dev &a = w.add(0x01, 1000, 50), &b = w.add(0x02, 0xFFFF0000, 50);
    CHECK(connect(w, a, b));
    setup(w, a, LEVEL_BRIDGE, 1);
    CHECK(w.until([&] { return a.s.phase() == Phase::Playing; }, 6000));
    w.step(1500);
    // 3 s outage: LINK LOST, frozen, both must ready again, game continues.
    w.down = true;
    w.step(2100);
    CHECK(a.s.linkLost() && b.s.linkLost());
    CHECK(a.s.phase() == Phase::Paused && a.s.pauseWhy() == Why::Link);
    w.step(900);
    w.down = false;
    CHECK(w.until([&] { return !a.s.linkLost() && !b.s.linkLost(); }, 1500));
    CHECK(w.until([&] { return a.s.phase() == Phase::Playing && b.s.phase() == Phase::Playing; }, 6000));
    // 7 s outage: back to the lobby, progress kept as a checkpoint.
    w.until([&] { return a.s.run().segment >= 1 && a.s.phase() == Phase::Playing; }, 30000, 2);
    const uint8_t seg = a.s.run().segment;
    w.down = true;
    w.step(7200);
    CHECK(a.s.phase() == Phase::Lobby && b.s.phase() == Phase::Lobby);
    CHECK_EQ(a.s.hostState().progress[LEVEL_BRIDGE], seg);
    CHECK_EQ(a.clears + b.clears, 0);  // no partner, no automatic clear
    w.down = false;
    CHECK(w.until([&] { return a.s.phase() == Phase::Playing; }, 8000));
    CHECK_EQ(a.s.run().segment, seg);  // restarts the current checkpoint
    CHECK(w.until([&] { return a.clears && b.clears; }, 90000, 2));
    checkConsistent(a, b, "link loss");
    // Partner gone for good: nothing clears, the host stays paused/lobby.
    CHECK(w.until([&] { return a.s.phase() == Phase::Lobby && b.s.phase() == Phase::Lobby; }, 5000));
    setup(w, a, LEVEL_RELAY, 0);
    CHECK(w.until([&] { return a.s.phase() == Phase::Playing; }, 6000));
    w.down = true;
    w.step(20000);
    CHECK(a.s.phase() == Phase::Lobby);
    CHECK_EQ(a.clears, 1);
}

void testDelayedCommit() {
    World w;
    Dev &a = w.add(0x01, 50, 60), &b = w.add(0x02, 0xFFFFFF00, 60);
    CHECK(connect(w, a, b));
    // Hold back COMMIT and STATE (which also carries the start) until after the start.
    bool hold = true;
    w.drop = [&](int from, int, const Bytes &p) {
        return hold && from == a.idx && (p[4] == (uint8_t)Type::Commit || p[4] == (uint8_t)Type::State);
    };
    setup(w, a, LEVEL_RELAY, 0);
    CHECK(w.until([&] { return a.s.phase() == Phase::Countdown; }, 3000));
    w.step(3500);  // start time passed while the client never heard it
    CHECK(b.s.phase() != Phase::Playing);
    hold = false;
    CHECK(w.until([&] { return a.s.stats().sync_pauses + b.s.stats().sync_pauses > 0; }, 2000));
    CHECK(w.until([&] { return a.clears && b.clears; }, 60000, 2));
    checkConsistent(a, b, "delayed commit");
    printf("delayed commit: sync pauses host %u client %u, then cleared\n", (unsigned)a.s.stats().sync_pauses,
           (unsigned)b.s.stats().sync_pauses);
}

void testDuplicateAction() {
    World w;
    Dev &a = w.add(0x01, 50, 70), &b = w.add(0x02, 60, 70);
    CHECK(connect(w, a, b));
    Bytes catchpkt;
    w.tap = [&](int from, int, const Bytes &p) {
        if (from == b.idx && p[4] == (uint8_t)Type::Input && p.size() == kHeaderLen + InputMsg::kSize &&
            p[kHeaderLen] == (uint8_t)In::Catch)
            catchpkt = p;
    };
    setup(w, a, LEVEL_RELAY, 1);  // the client catches ball 0
    CHECK(w.until([&] { return !catchpkt.empty() && a.s.resolved() >= 1 && a.s.phase() == Phase::Playing; }, 20000));
    b.use_bot = false;  // nothing else in flight from the client
    w.step(300);
    const int16_t charge = a.s.charge();
    const uint32_t dups = a.s.stats().dup_rel;
    a.s.onPacket(b.mac, catchpkt.data(), catchpkt.size(), w.local(a));  // the same packet again
    CHECK_EQ(a.s.stats().dup_rel, dups + 1);
    // The same action again under the next reliable id and the current epoch (a replayed action).
    Bytes again = catchpkt;
    const uint16_t rel = (uint16_t)(b.s.inputHorizonRel() + 1);
    again[18] = (uint8_t)rel, again[19] = (uint8_t)(rel >> 8);
    again[kHeaderLen + 1] = (uint8_t)a.s.epoch(), again[kHeaderLen + 2] = (uint8_t)(a.s.epoch() >> 8);
    again[kHeaderLen + 3] = 0, again[kHeaderLen + 4] = 0;  // ball 0, already settled
    const uint32_t dact = a.s.stats().dup_action;
    a.s.onPacket(b.mac, again.data(), again.size(), w.local(a));
    CHECK_EQ(a.s.stats().dup_action, dact + 1);
    CHECK_EQ(a.s.charge(), charge);
}

void testCatchupLimit() {
    World w;
    Dev &a = w.add(0x01, 50, 80), &b = w.add(0x02, 60, 80);
    CHECK(connect(w, a, b));
    setup(w, a, LEVEL_BRIDGE, 0);
    CHECK(w.until([&] { return b.s.phase() == Phase::Playing; }, 6000));
    w.step(1000);
    b.paused = true;  // the client's loop stalls for 0.7 s
    w.step(700);
    b.paused = false;
    w.step(50);
    // The stalled client cannot catch up 70 ticks in one go (limit 50), and the host
    // saw its input horizon stop: either way the run is resynchronised, not judged.
    CHECK(b.s.stats().catchup_limit + a.s.stats().sync_pauses + b.s.stats().sync_pauses >= 1);
    printf("catch-up: client limit hits %u, sync pauses host %u client %u\n", (unsigned)b.s.stats().catchup_limit,
           (unsigned)a.s.stats().sync_pauses, (unsigned)b.s.stats().sync_pauses);
    CHECK(w.until([&] { return a.clears && b.clears; }, 90000, 2));
    checkConsistent(a, b, "catch-up");
}

void testRelWrap() {
    World w;
    Dev &a = w.add(0x01, 50, 90), &b = w.add(0x02, 60, 90);
    CHECK(connect(w, a, b));
    a.use_bot = b.use_bot = false;  // stay in the lobby
    w.step(100);
    // 66 000 lobby inputs: the 16-bit reliable ids wrap; every one is delivered once.
    for (int i = 0; i < 66000; ++i) {
        b.s.lobbySwap(w.local(b));
        w.step(5);
    }
    w.step(500);
    CHECK_EQ(a.s.hostState().swap, 0);
    CHECK(b.s.inputHorizonRel() < 1000);  // wrapped
    CHECK_EQ(b.s.stats().rel_overflow, 0);
    CHECK(!a.s.linkLost());
}


// ---------------------------------------------------------------- review 44 follow-ups

bool noteAfter(const Dev &d, size_t from, NoteKind k, int32_t a = -1) {
    for (size_t i = from; i < d.notes.size(); ++i)
        if (d.notes[i].kind == k && (a < 0 || d.notes[i].a == a)) return true;
    return false;
}

size_t firstNote(const Dev &d, size_t from, NoteKind k, int32_t a = -1) {
    for (size_t i = from; i < d.notes.size(); ++i)
        if (d.notes[i].kind == k && (a < 0 || d.notes[i].a == a)) return i;
    return (size_t)-1;
}

void testCancelInvite() {  // F1: cancelling tells the invited device
    World w;
    Dev &a = w.add(0x01, 10, 110), &b = w.add(0x02, 20, 110);
    a.use_bot = b.use_bot = false;
    a.s.startDiscovery(w.local(a));
    b.s.startDiscovery(w.local(b));
    CHECK(w.until([&] { return a.s.peerCount() && b.s.peerCount(); }, 1500));
    CHECK(a.s.invite(b.mac, w.local(a)));
    CHECK(w.until([&] { return b.s.phase() == Phase::Invited; }, 500));
    a.s.cancelInvite(w.local(a));
    CHECK(a.s.phase() == Phase::Discover);
    CHECK(w.until([&] { return b.s.phase() == Phase::Discover; }, 200));
    b.s.answerInvite(true, w.local(b));  // too late: nothing to accept
    w.step(500);
    CHECK(!b.s.inSession() && !a.s.inSession());
}

// F2: one-way loss while the client runs; the frozen client must not be judged.
void oneWay(bool host_to_client) {
    World w;
    Dev &a = w.add(0x01, 0x00001000, 111), &b = w.add(0x02, 0x7FFFFFF0, 111);
    CHECK(connect(w, a, b));
    setup(w, a, LEVEL_BRIDGE, 1);  // first = slot 1: the client runs segments 1-2
    CHECK(w.until([&] { return a.s.phase() == Phase::Playing && b.s.phase() == Phase::Playing; }, 8000));
    CHECK(bridgeRunner(a.s.run().segment, a.s.run().first) == 1);
    w.step(1000);
    const size_t n0 = a.notes.size();
    if (host_to_client) w.drop = [](int from, int to, const Bytes &) { return from == 0 && to == 1; };
    else w.drop = [](int from, int to, const Bytes &) { return from == 1 && to == 0; };
    w.step(3500);
    char msg[48];
    snprintf(msg, sizeof(msg), "one-way loss %s", host_to_client ? "host->client" : "client->host");
    CHECK_MSG(!noteAfter(a, n0, NoteKind::RunEnd, (int32_t)Outcome::Fall), msg);
    CHECK_MSG(a.s.phase() == Phase::Paused || a.s.phase() == Phase::Preparing, msg);
    w.drop = nullptr;
    CHECK_MSG(w.until([&] { return a.clears && b.clears; }, 90000, 2), msg);
    checkConsistent(a, b, msg);
}

void testLateEdges() {  // F3: a debounced key reaches the session ~55-60 ms after its edge
    for (int margin : {70, 40}) {
        World w;
        Dev &a = w.add(0x01, 100, 112), &b = w.add(0x02, 200, 112);
        a.s.setInputDelayMs((uint32_t)margin);
        CHECK(connect(w, a, b));
        setup(w, a, LEVEL_RELAY, 0);  // the host catches ball 0
        CHECK(w.until([&] { return a.s.phase() == Phase::Playing; }, 8000));
        a.use_bot = false;
        const uint32_t edge = a.s.run().start + (uint32_t)relay::arrival(0, 0) + 170;  // host: local == session ms
        CHECK(w.until([&] { return (int32_t)(w.local(a) - (edge + 60)) >= 0; }, 3000));
        a.s.actionDown(edge, w.local(a));
        const Session::Feedback &fb = a.s.feedback();
        char msg[48];
        snprintf(msg, sizeof(msg), "dt=+170 delivered 60 ms late, margin %d ms", margin);
        if (margin == 70) CHECK_MSG(fb.ball == 0 && fb.result == RES_NORMAL, msg);
        else CHECK_MSG(fb.ball == 0 && fb.result == RES_MISS, msg);  // the r3 margin: judged MISS
    }
    // Whole games with every press delivered 55 ms late on both sides.
    for (int level = 0; level < LEVEL_COUNT; ++level) {
        World w;
        Dev &a = w.add(0x01, 0xFFFFF000, 113 + level), &b = w.add(0x02, 77, 113 + level);
        Bot::Skill sk;
        sk.jitter_ms = 120;
        sk.deliver_delay_ms = 55;
        a.bot.skill() = sk, b.bot.skill() = sk;
        CHECK(connect(w, a, b));
        const GameResult g = playLevel(w, a, b, level, 1, 120000);
        char msg[48];
        snprintf(msg, sizeof(msg), "level %d with 55 ms key delivery", level);
        CHECK_MSG(g.cleared, msg);
        CHECK_MSG(a.s.stats().sync_pauses + b.s.stats().sync_pauses == 0, msg);
        checkConsistent(a, b, msg);
    }
}

void testLateBridgeRequest() {  // F4: a bridge request 450 ms late resynchronises instead of costing a fall
    World w;
    Dev &a = w.add(0x01, 1, 114), &b = w.add(0x02, 2, 114);
    CHECK(connect(w, a, b));
    bool slow = true;
    w.extra = [&](int from, int, const Bytes &p) {
        return slow && from == 1 && p.size() == kHeaderLen + InputMsg::kSize && p[4] == (uint8_t)Type::Input &&
                       p[kHeaderLen] == (uint8_t)In::BridgeReq
                   ? 450
                   : 0;
    };
    setup(w, a, LEVEL_BRIDGE, 0);  // the host runs, the client builds
    const size_t n0 = a.notes.size();
    CHECK(w.until([&] { return noteAfter(a, n0, NoteKind::SyncPause) || noteAfter(a, n0, NoteKind::RunEnd, (int32_t)Outcome::Fall); }, 20000, 2));
    const size_t sync = firstNote(a, n0, NoteKind::SyncPause), fall = firstNote(a, n0, NoteKind::RunEnd, (int32_t)Outcome::Fall);
    CHECK(sync != (size_t)-1 && (fall == (size_t)-1 || sync < fall));
    CHECK(a.s.stats().too_old_inputs >= 1);
    slow = false;
    CHECK(w.until([&] { return a.clears && b.clears; }, 90000, 2));
    checkConsistent(a, b, "late bridge request");
}

void testClearDuringLinkDrop() {  // L4: a level won during its banner is not lost to a long outage
    World w;
    Dev &a = w.add(0x01, 1, 115), &b = w.add(0x02, 2, 115);
    CHECK(connect(w, a, b));
    setup(w, a, LEVEL_RELAY, 0);
    CHECK(w.until([&] { return a.s.phase() == Phase::RunEnd && a.s.lastOutcome() == Outcome::LevelClear; }, 60000, 2));
    w.down = true;
    w.step(8000);
    CHECK(a.s.hostState().cleared & (1 << LEVEL_RELAY));
    CHECK_EQ(a.clears, 1);
    w.down = false;
    CHECK(w.until([&] { return b.clears == 1; }, 3000));  // told by the clear counter when the link returns
    w.step(3000);
    CHECK_EQ(a.clears, 1);
}

void testMashing() {  // L1: a runner mashing the key neither overflows nor resyncs
    World w;
    Dev &a = w.add(0x01, 1, 116), &b = w.add(0x02, 2, 116);
    CHECK(connect(w, a, b));
    setup(w, a, LEVEL_BRIDGE, 1);  // the client runs
    CHECK(w.until([&] { return b.s.phase() == Phase::Playing; }, 8000));
    const uint64_t t0 = w.t;
    while (w.t - t0 < 9000) {
        if (b.s.phase() == Phase::Playing) b.s.actionDown(w.local(b), w.local(b));
        w.step(30);
    }
    CHECK_EQ(b.s.stats().too_old_inputs + a.s.stats().too_old_inputs, 0);
    CHECK(b.s.bridge().jumps() <= BridgeRun::kMaxJumps);
    checkConsistent(a, b, "mashing");
}


// ---------------------------------------------------------------- SPLIT (chapter 1)

// Waits until both devices play section `seg` of SPLIT.
bool splitAt(World &w, Dev &a, Dev &b, int seg, uint32_t timeout = 60000) {
    return w.until([&] {
        return a.s.phase() == Phase::Playing && b.s.phase() == Phase::Playing && a.s.run().level == LEVEL_SPLIT &&
               a.s.run().segment == seg && b.s.run().segment == seg;
    }, timeout, 2);
}

void testSplitPause() {
    World w;
    Dev &a = w.add(0x01, 1000, 120), &b = w.add(0x02, 0xFFFFFF00, 120);
    CHECK(connect(w, a, b));
    setup(w, a, LEVEL_SPLIT, 0);
    CHECK(splitAt(w, a, b, 2));
    // Both runners well into section 2, past at least one flag each.
    CHECK(w.until([&] { return a.s.split().cur().r[0].flag >= 164 && a.s.split().cur().r[1].flag >= 110; }, 30000, 2));
    w.step(500);
    b.s.pauseKey(w.local(b));
    CHECK(w.until([&] { return a.s.phase() == Phase::Paused && b.s.phase() == Phase::Paused; }, 500));
    const int16_t base = a.s.hostState().base;
    a.use_bot = b.use_bot = false;
    w.step(3000);
    a.s.actionDown(w.local(a), w.local(a));
    b.s.actionDown(w.local(b), w.local(b));
    CHECK(w.until([&] { return a.s.phase() == Phase::Countdown && b.s.phase() == Phase::Countdown; }, 1000));
    // Resumes at the last flags (not the section start), the same on both boards.
    const SplitState &ha = a.s.split().cur(), &hb = b.s.split().cur();
    CHECK(ha.r[0].flag >= 164 && ha.r[1].flag >= 110);
    CHECK(ha.r[0].x == ha.r[0].flag * 100 && ha.r[1].x == ha.r[1].flag * 100);
    CHECK_EQ(splitHash(ha), splitHash(hb));
    CHECK_EQ(a.s.run().segment, 2);
    printf("split pause: resume base 0x%04x (flags %d / %d)\n", (unsigned)(uint16_t)a.s.run().base, ha.r[0].flag,
           ha.r[1].flag);
    (void)base;
    a.use_bot = b.use_bot = true;
    CHECK(w.until([&] { return a.clears && b.clears; }, 60000, 2));
    checkConsistent(a, b, "split pause");
}

// The client's key edges reach the host late: within the history the host rewinds and the
// result is the same; beyond it the run is resynchronised, never judged on a guess.
void testSplitLateHold() {
    for (int late : {60, 300, 900}) {
        World w;
        Dev &a = w.add(0x01, 7, 121), &b = w.add(0x02, 0x80000000, 121);
        CHECK(connect(w, a, b));
        w.extra = [&](int from, int, const Bytes &p) {
            return from == b.idx && p.size() == kHeaderLen + InputMsg::kSize && p[4] == (uint8_t)Type::Input &&
                           p[kHeaderLen] == (uint8_t)In::Hold
                       ? late
                       : 0;
        };
        setup(w, a, LEVEL_SPLIT, 0);
        char msg[48];
        snprintf(msg, sizeof(msg), "split hold %d ms late", late);
        if (late > 600) {  // too late to place: a resync first, then the link recovers
            CHECK_MSG(w.until([&] { return a.s.stats().sync_pauses > 0; }, 60000, 2), msg);
            CHECK_MSG(a.clears == 0, msg);
            late = 0;
        }
        CHECK_MSG(w.until([&] { return a.clears && b.clears; }, 120000, 2), msg);
        checkConsistent(a, b, msg);
        const Stats &h = a.s.stats();
        printf("%s: host rewinds %u, too old %u, sync pauses %u/%u, hash checks %u\n", msg,
               (unsigned)a.s.split().rewinds(), (unsigned)h.too_old_inputs, (unsigned)h.sync_pauses,
               (unsigned)b.s.stats().sync_pauses, (unsigned)b.s.stats().hash_checks);
        if (late) CHECK_MSG(h.sync_pauses + b.s.stats().sync_pauses == 0, msg);
        else CHECK_MSG(h.sync_pauses >= 1, msg);
    }
}

void testSplitMashing() {  // the client hammers A for 9 s: no overflow, no resync, same world
    World w;
    Dev &a = w.add(0x01, 1, 122), &b = w.add(0x02, 2, 122);
    CHECK(connect(w, a, b));
    setup(w, a, LEVEL_SPLIT, 0);
    CHECK(splitAt(w, a, b, 2));
    b.use_bot = false;
    const uint64_t t0 = w.t;
    bool down = false;
    while (w.t - t0 < 9000) {
        if (b.s.phase() == Phase::Playing) {
            down = !down;
            if (down) b.s.actionDown(w.local(b), w.local(b));
            else b.s.actionUp(w.local(b), w.local(b));
        }
        w.step(30);
    }
    CHECK_EQ(b.s.stats().too_old_inputs + a.s.stats().too_old_inputs, 0);
    CHECK_EQ(b.s.stats().rel_overflow + a.s.stats().rel_overflow, 0);
    CHECK_EQ(a.s.stats().sync_pauses + b.s.stats().sync_pauses, 0);
    CHECK(b.s.split().edges() <= SplitRun::kMaxEdges);
    checkConsistent(a, b, "split mashing");
    CHECK(b.s.stats().hash_checks > 20);
    b.use_bot = true;
    CHECK(w.until([&] { return a.clears && b.clears; }, 90000, 2));
}

void testSplitLinkLoss() {
    World w;
    Dev &a = w.add(0x01, 1000, 123), &b = w.add(0x02, 0xFFFF0000, 123);
    CHECK(connect(w, a, b));
    setup(w, a, LEVEL_SPLIT, 1);
    CHECK(splitAt(w, a, b, 1));
    w.step(1500);
    w.down = true;  // 3 s: LINK LOST, both ready again, the section goes on
    w.step(3000);
    CHECK(a.s.phase() == Phase::Paused && a.s.pauseWhy() == Why::Link);
    w.down = false;
    CHECK(w.until([&] { return a.s.phase() == Phase::Playing && b.s.phase() == Phase::Playing; }, 8000));
    CHECK_EQ(a.s.run().segment, 1);
    CHECK(splitAt(w, a, b, 2));
    w.down = true;  // 7 s: back to the lobby with the checkpoint kept (host side)
    w.step(7200);
    CHECK(a.s.phase() == Phase::Lobby && b.s.phase() == Phase::Lobby);
    CHECK_EQ(a.clears + b.clears, 0);
    w.down = false;
    CHECK(w.until([&] { return a.s.phase() == Phase::Playing; }, 8000));
    CHECK_EQ(a.s.run().level, LEVEL_SPLIT);
    CHECK_EQ(a.s.run().segment, 2);  // the current section again, not the prologue
    CHECK(w.until([&] { return a.clears && b.clears; }, 90000, 2));
    checkConsistent(a, b, "split link loss");
}

void testSplitOneWay(bool host_to_client) {  // a frozen client is never judged
    World w;
    Dev &a = w.add(0x01, 0x00001000, 124), &b = w.add(0x02, 0x7FFFFFF0, 124);
    CHECK(connect(w, a, b));
    setup(w, a, LEVEL_SPLIT, 0);
    CHECK(splitAt(w, a, b, 2));
    w.step(2000);
    if (host_to_client) w.drop = [](int from, int to, const Bytes &) { return from == 0 && to == 1; };
    else w.drop = [](int from, int to, const Bytes &) { return from == 1 && to == 0; };
    w.step(3500);
    char msg[48];
    snprintf(msg, sizeof(msg), "split one-way %s", host_to_client ? "host->client" : "client->host");
    CHECK_MSG(a.s.phase() == Phase::Paused || a.s.phase() == Phase::Preparing, msg);
    CHECK_MSG(a.clears == 0, msg);
    w.drop = nullptr;
    CHECK_MSG(w.until([&] { return a.clears && b.clears; }, 90000, 2), msg);
    checkConsistent(a, b, msg);
}

// ---------------------------------------------------------------- fault matrix

struct Tally {
    int games = 0, cleared = 0, with_pause = 0, exited = 0;
    uint32_t sync = 0, links = 0, retx = 0, lost = 0, dup = 0;
};

void stress(const char *name, int games, double loss, double dup, int dmax, bool bursts, Tally *t) {
    World w;
    w.rng.s = 0xC0FFEE ^ (uint32_t)games ^ (bursts ? 0x55 : 0);
    w.loss = loss, w.dup = dup, w.dmin = 0, w.dmax = dmax;
    Dev &a = w.add(0x01, 0xFFFFE000, 100), &b = w.add(0x02, 0x12345678, 200);
    Bot::Skill sk;
    sk.jitter_ms = 80;
    a.bot.skill() = sk, b.bot.skill() = sk;
    if (!connect(w, a, b)) {
        CHECK_MSG(false, "connect under faults");
        return;
    }
    for (int g = 0; g < games; ++g) {
        ++t->games;
        const uint32_t sp0 = a.s.stats().sync_pauses + b.s.stats().sync_pauses;
        const uint32_t ll0 = a.s.stats().link_lost + b.s.stats().link_lost;
        const int ca = a.clears, cb = b.clears;
        setup(w, g % 2 ? b : a, g % LEVEL_COUNT, (g / 2) % 2);
        const uint64_t t0 = w.t;
        uint64_t burst_at = 0, burst_len = 0;
        if (bursts) burst_at = t0 + 5000 + w.rng.range(0, 15000), burst_len = (uint64_t)w.rng.range(2000, 5000);
        bool done = false;
        while (w.t - t0 < 240000) {
            if (bursts) w.down = w.t >= burst_at && w.t < burst_at + burst_len;
            w.step(2);
            if (a.clears > ca && b.clears > cb) {
                done = true;
                break;
            }
        }
        w.down = false;
        const uint32_t sp = a.s.stats().sync_pauses + b.s.stats().sync_pauses - sp0;
        const uint32_t ll = a.s.stats().link_lost + b.s.stats().link_lost - ll0;
        t->sync += sp, t->links += ll;
        if (sp || ll) ++t->with_pause;
        if (done) {
            ++t->cleared;
            w.until([&] { return a.s.phase() == Phase::Lobby && b.s.phase() == Phase::Lobby; }, 8000, 2);
        } else {
            ++t->exited;  // safe exit: leave and pair again
            printf("  %s game %d not cleared in 240 s: host %s, client %s\n", name, g, phaseName(a.s.phase()),
                   phaseName(b.s.phase()));
            a.s.leave(ByeReason::Exit, w.local(a));
            w.step(200);
            a.s.reset(), b.s.reset();
            if (!connect(w, a, b)) break;
        }
        if (a.clears - ca > 1 || b.clears - cb > 1)
            printf("  %s game %d: clears host +%d client +%d\n", name, g, a.clears - ca, b.clears - cb);
        CHECK_MSG(a.clears - ca <= 1 && b.clears - cb <= 1, "no double settlement");
    }
    t->retx = a.s.stats().retransmits + b.s.stats().retransmits;
    t->lost = w.lost, t->dup = w.duped;
    checkConsistent(a, b, name);
    printf("%s: %d games, %d cleared, %d with safe pauses (%u sync, %u link lost), %d exited; packets %u sent %u lost "
           "%u duplicated, %u retransmits; hash checks %u/%u, mismatches %u/%u\n",
           name, t->games, t->cleared, t->with_pause, t->sync, t->links, t->exited, w.sent, t->lost, t->dup, t->retx,
           a.s.stats().hash_checks, b.s.stats().hash_checks, a.s.stats().hash_mismatch, b.s.stats().hash_mismatch);
}

void testFaultMatrix() {
    Tally t;
    stress("loss10 dup10 delay0-120 x100", 100, 0.10, 0.10, 120, false, &t);
    CHECK_EQ(t.games, 100);
    CHECK_EQ(t.cleared + t.exited, 100);
    CHECK(t.cleared >= 90);  // pauses are allowed, a matrix of only pauses is not a pass
    Tally b;
    stress("bursts 2-5 s x20", 20, 0.0, 0.0, 10, true, &b);
    CHECK_EQ(b.games, 20);
    CHECK(b.cleared >= 18);
    CHECK(b.links + b.sync >= 10);  // the outages were noticed
}

}  // namespace

int main(int argc, char **argv) {
    const bool quick = argc > 1 && !strcmp(argv[1], "--quick");
    testHandshake();
    testRejectAndBusy();
    testSimultaneous();
    testMismatch();
    testFullGames();
    testJourney();
    testRetry();
    testPause();
    testLinkLoss();
    testDelayedCommit();
    testDuplicateAction();
    testCatchupLimit();
    testCancelInvite();
    oneWay(true);
    oneWay(false);
    testLateEdges();
    testLateBridgeRequest();
    testClearDuringLinkDrop();
    testMashing();
    testSplitPause();
    testSplitLateHold();
    testSplitMashing();
    testSplitLinkLoss();
    testSplitOneWay(true);
    testSplitOneWay(false);
    if (!quick) {
        testRelWrap();
        testFaultMatrix();
    }
    return test_report("coop_session_test");
}
