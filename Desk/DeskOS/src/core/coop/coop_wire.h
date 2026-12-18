// Star Relay (双星接力) co-op protocol: wire format, version 1.
// Pure standard C++ (shared by the C6 and the future S3 firmware, host-tested).
// Every field is written explicitly in little-endian order; no struct or float
// is ever copied to the wire. Contract and golden bytes: Desk/docs/42_COOP_PROTOCOL.md.
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace coop {

constexpr size_t kMaxPacket = 250;  // ESP-NOW v1 payload limit
constexpr size_t kHeaderLen = 24;
constexpr size_t kMaxPayload = kMaxPacket - kHeaderLen;
constexpr uint16_t kMagic = 0x5253;  // bytes 0x53 0x52 = "SR"
constexpr uint8_t kProtoMajor = 1, kProtoMinor = 0;
constexpr uint32_t kGameId = 0x52545344;  // bytes "DSTR"

enum class Type : uint8_t {
    Discover = 1, Invite = 2, InviteReply = 3, Ping = 4, Pong = 5, State = 6,
    Prepare = 7, Ready = 8, Commit = 9, Input = 10, Event = 11, Bye = 12, Ack = 13,
};
constexpr uint8_t kTypeMax = 13;
const char *typeName(Type t);

enum : uint8_t { F_RELIABLE = 1, F_HOST = 2 };

struct Header {
    uint8_t major = kProtoMajor, minor = kProtoMinor;
    Type type = Type::Ack;
    uint8_t flags = 0;
    uint16_t len = 0;       // payload bytes after the header
    uint32_t session = 0;   // 0 before a session exists
    uint16_t epoch = 0;     // run epoch of the sender when sent
    uint16_t seq = 0;       // per-sender packet counter (wraps)
    uint16_t ack = 0;       // last in-order reliable id received from the peer
    uint16_t rel = 0;       // reliable id of this packet, 0 = unreliable
    uint32_t tick = 0;      // sender clock (session ms once synced, local ms before)
};

class Writer {
public:
    Writer(uint8_t *p, size_t cap) : p_(p), cap_(cap) {}
    void u8(uint8_t v) { put(&v, 1); }
    void u16(uint16_t v) { uint8_t b[2] = {(uint8_t)v, (uint8_t)(v >> 8)}; put(b, 2); }
    void u32(uint32_t v) {
        uint8_t b[4] = {(uint8_t)v, (uint8_t)(v >> 8), (uint8_t)(v >> 16), (uint8_t)(v >> 24)};
        put(b, 4);
    }
    void i16(int16_t v) { u16((uint16_t)v); }
    void i32(int32_t v) { u32((uint32_t)v); }
    void bytes(const void *d, size_t n) { put(d, n); }
    size_t size() const { return n_; }
    bool ok() const { return ok_; }

private:
    void put(const void *d, size_t n);
    uint8_t *p_;
    size_t cap_, n_ = 0;
    bool ok_ = true;
};

class Reader {
public:
    Reader(const uint8_t *p, size_t n) : p_(p), n_(n) {}
    uint8_t u8() { uint8_t b[1] = {0}; get(b, 1); return b[0]; }
    uint16_t u16() { uint8_t b[2] = {0, 0}; get(b, 2); return (uint16_t)(b[0] | b[1] << 8); }
    uint32_t u32() {
        uint8_t b[4] = {0, 0, 0, 0};
        get(b, 4);
        return (uint32_t)b[0] | (uint32_t)b[1] << 8 | (uint32_t)b[2] << 16 | (uint32_t)b[3] << 24;
    }
    int16_t i16() { return (int16_t)u16(); }
    int32_t i32() { return (int32_t)u32(); }
    void bytes(void *d, size_t n) { get(d, n); }
    size_t left() const { return n_ - i_; }
    bool ok() const { return ok_; }

private:
    void get(void *d, size_t n);
    const uint8_t *p_;
    size_t n_, i_ = 0;
    bool ok_ = true;
};

enum class Decode : uint8_t { Ok, Short, TooLong, BadMagic, BadVersion, BadLength, UnknownType, BadPayload };
const char *decodeName(Decode d);

void putHeader(Writer &w, const Header &h);
// Validates length, magic, major version, length field and type.
Decode decodeHeader(const uint8_t *d, size_t n, Header *h);

// ---- payloads (fixed sizes; each has put()/get()) ----

// SPLIT needs no capability bit: config v4 (version and hash) already refuses older builds,
// and a new bit would change the frozen golden bytes.
enum Caps : uint16_t { CAP_RELAY = 1, CAP_BRIDGE = 2 };
constexpr uint16_t kCapsRequired = CAP_RELAY | CAP_BRIDGE;

struct Hello {  // 30 bytes
    uint32_t game_id = kGameId;
    uint16_t config_ver = 0;
    uint32_t config_hash = 0;
    uint16_t caps = 0;
    uint32_t nonce = 0;  // random per boot: tells a restarted peer apart
    char fw[14] = {};    // firmware label, zero padded, informational
    void put(Writer &w) const;
    bool get(Reader &r);
    static constexpr size_t kSize = 30;
};

enum class Reject : uint8_t { None = 0, Declined = 1, Busy = 2, Version = 3, Config = 4, Game = 5, Caps = 6 };
const char *rejectName(Reject r);

struct InviteReply {  // 32 bytes
    uint8_t accept = 0;
    Reject reason = Reject::None;
    Hello hello;
    void put(Writer &w) const;
    bool get(Reader &r);
    static constexpr size_t kSize = 2 + Hello::kSize;
};

struct Ping {  // 10 bytes; client heartbeat + clock probe + input horizon
    uint32_t t0 = 0;        // client local ms
    uint32_t horizon = 0;   // client game tick: all inputs up to it were sent ...
    uint16_t rel_upto = 0;  // ... with reliable ids up to this one
    void put(Writer &w) const;
    bool get(Reader &r);
    static constexpr size_t kSize = 10;
};

struct Pong {  // 8 bytes
    uint32_t t0 = 0;  // echoed
    uint32_t t1 = 0;  // host session ms when the ping was handled
    void put(Writer &w) const;
    bool get(Reader &r);
    static constexpr size_t kSize = 8;
};

// Host phases as sent in StateMsg.phase.
enum WirePhase : uint8_t {
    WP_LOBBY = 1, WP_PREPARING = 2, WP_COUNTDOWN = 3, WP_PLAYING = 4, WP_RUNEND = 5, WP_PAUSED = 6, WP_LEVELCLEAR = 7,
};

// Host-authoritative snapshot; a newer one (by header seq) replaces older ones.
struct StateMsg {  // 39 bytes
    uint8_t phase = 0, reason = 0, ready = 0, level = 0, segment = 0, first = 0, swap = 0, cleared = 0;
    uint8_t clears = 0;  // level clears in this session (wraps): a missed LevelClear phase is still noticed
    uint8_t progress[2] = {0, 0};
    uint16_t attempt = 0;
    int16_t base = 0;
    uint32_t start = 0;  // run start, session ms
    int16_t charge = 0;
    uint16_t next_ball = 0;
    uint16_t results = 0;  // relay: 2 bits per committed ball, ball k at bits 2*(k%8)
    uint8_t outcome = 0;
    uint8_t nevents = 0;     // bridge: EVENTs the host committed in this run
    uint32_t confirmed = 0;  // bridge: confirmed game tick
    uint32_t hash = 0;       // state hash at the last commit point
    uint32_t clear_ms = 0;   // level clear time (LevelClear)
    void put(Writer &w) const;
    bool get(Reader &r);
    static constexpr size_t kSize = 39;
};

struct RunMsg {  // PREPARE, 10 bytes
    uint16_t epoch = 0;
    uint8_t level = 0, segment = 0, first = 0, reason = 0;
    uint16_t attempt = 0;
    int16_t base = 0;
    void put(Writer &w) const;
    bool get(Reader &r);
    static constexpr size_t kSize = 10;
};

struct ReadyMsg {  // READY, 2 bytes
    uint16_t epoch = 0;
    void put(Writer &w) const;
    bool get(Reader &r);
    static constexpr size_t kSize = 2;
};

struct CommitMsg {  // COMMIT, 6 bytes
    uint16_t epoch = 0;
    uint32_t start = 0;  // session ms, in the future when sent
    void put(Writer &w) const;
    bool get(Reader &r);
    static constexpr size_t kSize = 6;
};

enum class In : uint8_t {
    LobbyLevel = 1, LobbySwap = 2, LobbyReady = 3, Pause = 4, PauseReady = 5,
    Catch = 6, Jump = 7, BridgeReq = 8, SyncReq = 9,
    Hold = 10,  // SPLIT: the client's key edge; tick = the tick it takes effect, arg 1 down / 0 up
};
// Host-committed bridge / host runner's jump / SPLIT: the host's key edge (as In::Hold)
enum class Ev : uint8_t { Bridge = 1, Jump = 2, Hold = 3 };

struct InputMsg {  // INPUT (client -> host) and EVENT (host -> client), 11 bytes
    uint8_t kind = 0;
    uint16_t epoch = 0;
    uint16_t id = 0;     // unique per epoch and sender (dedup)
    uint32_t tick = 0;   // game tick of the action (relative to run start)
    int16_t arg = 0;
    void put(Writer &w) const;
    bool get(Reader &r);
    static constexpr size_t kSize = 11;
};

enum class ByeReason : uint8_t { Exit = 1, Timeout = 2, Alert = 3, Error = 4, Busy = 5 };

struct ByeMsg {  // 1 byte
    uint8_t reason = 0;
    void put(Writer &w) const;
    bool get(Reader &r);
    static constexpr size_t kSize = 1;
};

// Builds a packet (header.len is filled in); returns 0 if it does not fit.
template <class P>
size_t buildPacket(uint8_t *out, size_t cap, Header h, const P *payload) {
    h.len = payload ? (uint16_t)P::kSize : 0;
    Writer w(out, cap);
    putHeader(w, h);
    if (payload) payload->put(w);
    return w.ok() && w.size() <= kMaxPacket ? w.size() : 0;
}

// Minimum payload size per type (0 for Ack); used by decode and tests.
size_t payloadSize(Type t);

uint32_t fnv1a(const uint8_t *d, size_t n, uint32_t h = 2166136261u);

}  // namespace coop
