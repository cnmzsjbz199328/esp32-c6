// Star Relay session: discovery, invitation, reliable channel, clock offset,
// lobby, PREPARE/READY/COMMIT starts, host-committed game progress, pause,
// link loss and epochs. Pure C++: the caller supplies local milliseconds
// (uint32, may wrap), received packets and a Transport; there is no global
// state, so tests run two sessions side by side. Loop task only on devices.
// Protocol contract: Desk/docs/42_COOP_PROTOCOL.md.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "coop_config.h"
#include "coop_game.h"
#include "coop_wire.h"

namespace coop {

struct Mac {
    uint8_t b[6];
    bool operator==(const Mac &o) const;
    bool operator!=(const Mac &o) const { return !(*this == o); }
    bool zero() const;
};
extern const Mac kBroadcast;
int macCmp(const Mac &a, const Mac &b);
void macCode(const Mac &m, char out[5]);  // 4 hex digits shown to people ("CEDC")

class Transport {
public:
    virtual ~Transport() {}
    virtual void send(const Mac &dst, const uint8_t *data, size_t len) = 0;
};

enum class Phase : uint8_t {
    Idle, Discover, Inviting, Invited,                                // no session yet
    Lobby, Preparing, Countdown, Playing, RunEnd, Paused, LevelClear,  // session
    Ended,
};
const char *phaseName(Phase p);

enum class Why : uint8_t { None = 0, User = 1, Alert = 2, Link = 3, Sync = 4 };
const char *whyName(Why w);

enum class End : uint8_t { None, LocalExit, PartnerLeft, Rejected, NoAnswer, Timeout };

enum class NoteKind : uint8_t {
    PairConfirmed, InviteIn, Rejected, NoAnswer, PartnerLeft, LinkLost, LinkBack, PartnerOffline,
    RunStart, RunEnd, LevelClear, SyncPause, Incompatible,
};
struct Note {
    NoteKind kind;
    int32_t a, b;
};

struct Peer {
    Mac mac;
    Hello hello;
    uint32_t seen;
    Reject why;  // None = compatible
};

struct RunDesc {
    uint16_t epoch = 0;
    uint8_t level = 0, segment = 0, first = 0;
    Why reason = Why::None;  // why this run was prepared (resume after a pause, ...)
    uint16_t attempt = 0;
    int16_t base = 0;        // relay: starting charge; bridge: start x in px
    uint32_t start = 0;      // session ms (valid once committed)
    bool committed = false;
};

struct Stats {
    uint32_t tx = 0, rx = 0, decode_err[8] = {}, wrong_session = 0, wrong_peer = 0, stale_epoch = 0;
    uint32_t dup_rel = 0, gap_rel = 0, dup_action = 0, retransmits = 0, rel_overflow = 0;
    uint32_t hash_checks = 0, hash_mismatch = 0, result_mismatch = 0, sync_pauses = 0, link_lost = 0;
    uint32_t late_events = 0, too_old_inputs = 0, commits = 0, runs = 0, catchup_limit = 0, stale_state = 0;
};

class Session {
public:
    static constexpr int kMaxPeers = 4;
    static constexpr int kOutbox = 16;

    void begin(const Mac &self, uint32_t nonce, const char *fw, Transport *t, uint32_t now);
    void setJourney(bool enabled) { journey_ = enabled; }  // host plays the product itinerary (chapter 1)
    bool journey() const { return journey_; }
    void setHello(const Hello &h);  // tests: pretend another build (version/config mismatch)
    // Worst-case time from a key edge to actionDown() on this device (debounce, polling,
    // one loop pass). Each device protects its own presses with it; default 70 ms.
    void setInputDelayMs(uint32_t ms) { input_delay_ms_ = ms; }
    uint32_t inputDelayMs() const { return input_delay_ms_; }

    // ---- before a session
    void startDiscovery(uint32_t now);
    void stopDiscovery();
    bool discovering(uint32_t now) const;
    int peerCount() const { return npeers_; }
    const Peer &peer(int i) const { return peers_[i]; }
    bool invite(const Mac &mac, uint32_t now);
    void cancelInvite(uint32_t now);  // tells the invited device (BYE) and searches again
    void answerInvite(bool accept, uint32_t now);
    const Mac &inviter() const { return invited_by_; }
    // ---- leave / reset
    void leave(ByeReason r, uint32_t now);  // notifies the partner, phase Ended
    void reset();                           // back to Idle, forgets the session

    // ---- network
    void onPacket(const Mac &src, const uint8_t *d, size_t n, uint32_t now);
    void tick(uint32_t now);

    // ---- user input (session)
    void lobbyLevel(uint32_t now);
    void lobbySwap(uint32_t now);
    void lobbyReady(uint32_t now);
    void actionDown(uint32_t edge_ms, uint32_t now);  // A down (game action / ready in pause / SPLIT hold)
    void actionUp(uint32_t edge_ms, uint32_t now);    // A up (SPLIT: release)
    void pauseKey(uint32_t now);                      // B click: pause, or ready to continue
    void localPause(Why why, uint32_t now);           // system overlay / local hitch

    // ---- state for UI, bots and tests
    Phase phase() const { return phase_; }
    bool inSession() const { return phase_ >= Phase::Lobby && phase_ <= Phase::LevelClear; }
    bool isHost() const { return host_; }
    uint8_t slot() const { return slot_; }
    const Mac &self() const { return self_; }
    const Mac &partner() const { return partner_; }
    uint32_t session() const { return session_; }
    uint16_t epoch() const { return epoch_; }
    bool linkLost() const { return link_lost_; }
    uint32_t lostFor(uint32_t now) const { return link_lost_ ? now - lost_since_ : 0; }
    bool clockOk() const { return clock_ok_; }
    int32_t offset() const { return off_; }
    uint32_t rtt() const { return best_rtt_; }
    uint32_t stime(uint32_t now) const { return now + (uint32_t)off_; }
    End endWhy() const { return end_; }
    Reject rejectWhy() const { return reject_; }
    const StateMsg &hostState() const { return hs_; }
    uint8_t ready() const { return hs_.ready; }
    Why pauseWhy() const { return (Why)(hs_.reason & 0x0f); }
    uint8_t pausedBy() const { return hs_.reason >> 4; }  // slot that asked for the pause
    const RunDesc &run() const { return run_; }
    int32_t runMs(uint32_t now) const { return (int32_t)(stime(now) - run_.start); }
    int16_t charge() const { return host_ ? charge_ : replica_charge_; }
    uint32_t resolved() const { return host_ ? next_ball_ : hs_.next_ball; }
    const RelayJudge &judge() const { return judge_; }
    const BridgeRun &bridge() const { return bridge_; }
    const SplitRun &split() const { return split_; }
    bool holding() const { return my_hold_; }  // SPLIT: the hold this device last put into the run
    bool frozen() const { return frozen_; }
    Outcome lastOutcome() const { return (Outcome)hs_.outcome; }
    uint32_t clearMs() const { return hs_.clear_ms; }
    struct Feedback {
        uint16_t ball = 0xffff;
        uint8_t result = 0;
        int16_t dt = 0;
        uint32_t at = 0;  // local ms
    };
    const Feedback &feedback() const { return fb_; }
    uint32_t lastPress() const { return last_press_; }  // local ms of the last game action
    const Stats &stats() const { return st_; }
    bool popNote(Note *n);
    // Committed relay result of ball k as known here (host: committed; client: from STATE).
    int committedResult(uint32_t ball) const;
    uint32_t stateHash() const;  // hash at the last commit point (host and client compute it the same way)
    uint16_t inputHorizonRel() const { return out_last_rel_; }

private:
    struct Out {
        uint16_t rel;
        Type type;
        uint8_t len;
        uint8_t data[16];
        uint32_t sent;
    };

    // transport helpers
    void sendRaw(const Mac &dst, Type t, const uint8_t *payload, size_t len, uint16_t rel, uint32_t session);
    template <class P>
    void sendTo(const Mac &dst, Type t, const P &p, uint32_t session);
    template <class P>
    bool sendReliable(Type t, const P &p);
    void sendAck();
    void retransmit(uint32_t now);
    void note(NoteKind k, int32_t a = 0, int32_t b = 0);
    // handshake
    Hello hello() const;
    Reject check(const Hello &h) const;
    void addPeer(const Mac &m, const Hello &h, uint32_t now);
    void establish(const Mac &partner, uint32_t session, uint32_t now);
    void onInvite(const Mac &src, const Header &h, Reader &r, uint32_t now);
    void onReply(const Mac &src, const Header &h, Reader &r, uint32_t now);
    void onSessionPacket(const Mac &src, const Header &h, Reader &r, uint32_t now);
    void deliver(const Header &h, Reader &r, uint32_t now);
    // host
    void hostTick(uint32_t now);
    void hostInput(const InputMsg &in, uint32_t now);
    void startRun(uint8_t level, uint8_t seg, uint8_t first, uint16_t attempt, int16_t base, Why reason,
                  uint32_t countdown_ms, uint32_t now);
    void commitRun(uint32_t now);
    void commitRelay(uint8_t from, uint16_t ball, uint8_t result, uint32_t now);
    void endRun(Outcome o, uint32_t now);
    void doPause(Why why, uint8_t by, uint32_t now);
    void finishLevel(uint32_t now);
    void setReady(uint8_t slot, bool on, uint32_t now);
    void hostBridgeAction(uint32_t press_tick, uint8_t from, uint32_t now);
    uint8_t &progress(uint8_t level);  // host: checkpoint segment of a level
    void sendState(uint32_t now);
    void fillState();
    // client
    void clientTick(uint32_t now);
    void clientState(const Header &h, const StateMsg &s, uint32_t now);
    void clientAdopt(uint16_t epoch, const RunDesc &d, uint32_t now);
    void clientInput(In kind, uint16_t id, uint32_t tick, int16_t arg);
    void clientSync(uint32_t now);
    // both
    void initRunGame();
    void playTick(uint32_t now);
    uint32_t gameTick(uint32_t now) const;
    void hashCommit();
    uint8_t runner() const;
    void splitKey(bool down, uint32_t edge, uint32_t now);
    void splitTick(uint32_t tick, uint32_t now);

    // identity / transport
    Mac self_{}, partner_{}, invite_to_{}, invited_by_{};
    uint32_t nonce_ = 0, rng_ = 1;
    char fw_[14] = {};
    Hello hello_override_{};
    bool have_override_ = false;
    Transport *t_ = nullptr;
    Phase phase_ = Phase::Idle;
    End end_ = End::None;
    Reject reject_ = Reject::None;
    // discovery / invite
    Peer peers_[kMaxPeers];
    int npeers_ = 0;
    uint32_t disc_until_ = 0, disc_next_ = 0;
    bool disc_on_ = false;
    uint32_t invite_session_ = 0, invite_until_ = 0, invite_next_ = 0;
    bool reply_pending_ = false;
    uint32_t reply_next_ = 0;
    // session
    uint32_t session_ = 0;
    bool host_ = false, journey_ = false;
    uint8_t slot_ = 0;
    uint16_t seq_ = 0, epoch_ = 0;
    uint32_t last_rx_ = 0, lost_since_ = 0, last_hb_ = 0, last_state_tx_ = 0;
    bool link_lost_ = false, offline_ = false, got_session_packet_ = false;
    // reliable channel
    Out out_[kOutbox];
    int nout_ = 0;
    uint16_t next_rel_ = 0, last_rx_rel_ = 0, out_last_rel_ = 0;
    // clock
    int32_t off_ = 0;
    bool clock_ok_ = false;
    uint32_t best_rtt_ = 0;
    struct Sample { uint32_t rtt; int32_t off; } samples_[8] = {};
    int nsamples_ = 0, sample_i_ = 0;
    // host-authoritative state (host: master copy; client: last received)
    StateMsg hs_{};
    uint16_t hs_seq_ = 0;
    bool have_hs_ = false, state_dirty_ = false;
    // run
    RunDesc run_{}, resume_{};
    uint32_t phase_at_ = 0, level_t0_ = 0, countdown_ms_ = 0, now_ = 0;
    uint16_t last_in_id_ = 0;
    uint32_t input_delay_ms_ = timing::kDefaultInputDelayMs;
    uint32_t last_jump_tick_ = 0xffffffffu;
    bool run_ready_ = false;   // host: client READY for run_.epoch
    bool frozen_ = false;      // client: waiting for the host after a local sync request
    uint16_t in_id_ = 0;
    // relay (host committed state / client replica)
    RelayJudge judge_;
    int16_t charge_ = 0, replica_charge_ = 0;
    uint32_t next_ball_ = 0, replica_next_ = 0;
    uint16_t results_ = 0;
    int8_t pending_[8];         // host: results that arrived ahead of order (index ball % 8)
    int8_t my_verdict_[8];      // client: own verdicts by ball % 8, -1 unknown
    bool sync_sent_ = false;
    // bridge
    BridgeRun bridge_;
    uint32_t horizon_ = 0;      // host: client inputs known up to this tick
    uint32_t confirmed_ = 0;
    uint32_t pending_horizon_ = 0;
    uint16_t pending_horizon_rel_ = 0;
    bool have_pending_horizon_ = false;
    uint16_t bridge_ids_ = 0;   // host: EVENTs sent in this run
    uint16_t events_rx_ = 0;    // client: EVENTs received in this run
    // split
    SplitRun split_;
    uint8_t split_progress_ = 0;  // host: SPLIT checkpoint (STATE.progress[] has room for two levels only)
    bool my_hold_ = false;
    uint32_t my_edge_tick_ = 0xffffffffu;  // tick of this device's last edge in the run
    // feedback / notes / stats
    Feedback fb_;
    uint32_t last_press_ = 0;
    Note notes_[8];
    int note_r_ = 0, note_n_ = 0;
    Stats st_;
    uint32_t hash_ = 0;
};

}  // namespace coop
