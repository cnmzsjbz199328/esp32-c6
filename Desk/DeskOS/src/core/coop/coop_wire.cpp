#include "coop_wire.h"

#include <string.h>

namespace coop {

void Writer::put(const void *d, size_t n) {
    if (!ok_ || n > cap_ - n_) {
        ok_ = false;
        return;
    }
    memcpy(p_ + n_, d, n);
    n_ += n;
}

void Reader::get(void *d, size_t n) {
    if (!ok_ || n > n_ - i_) {
        ok_ = false;
        memset(d, 0, n);
        return;
    }
    memcpy(d, p_ + i_, n);
    i_ += n;
}

const char *typeName(Type t) {
    static const char *const k[] = {"?", "DISCOVER", "INVITE", "INVITE_REPLY", "PING", "PONG", "STATE",
                                    "PREPARE", "READY", "COMMIT", "INPUT", "EVENT", "BYE", "ACK"};
    const uint8_t i = (uint8_t)t;
    return i <= kTypeMax ? k[i] : "?";
}

const char *decodeName(Decode d) {
    switch (d) {
        case Decode::Ok: return "ok";
        case Decode::Short: return "short";
        case Decode::TooLong: return "too_long";
        case Decode::BadMagic: return "bad_magic";
        case Decode::BadVersion: return "bad_version";
        case Decode::BadLength: return "bad_length";
        case Decode::UnknownType: return "unknown_type";
        case Decode::BadPayload: return "bad_payload";
    }
    return "?";
}

const char *rejectName(Reject r) {
    switch (r) {
        case Reject::None: return "none";
        case Reject::Declined: return "declined";
        case Reject::Busy: return "busy";
        case Reject::Version: return "version";
        case Reject::Config: return "config";
        case Reject::Game: return "game";
        case Reject::Caps: return "caps";
    }
    return "?";
}

size_t payloadSize(Type t) {
    switch (t) {
        case Type::Discover: return Hello::kSize;
        case Type::Invite: return Hello::kSize;
        case Type::InviteReply: return InviteReply::kSize;
        case Type::Ping: return Ping::kSize;
        case Type::Pong: return Pong::kSize;
        case Type::State: return StateMsg::kSize;
        case Type::Prepare: return RunMsg::kSize;
        case Type::Ready: return ReadyMsg::kSize;
        case Type::Commit: return CommitMsg::kSize;
        case Type::Input: return InputMsg::kSize;
        case Type::Event: return InputMsg::kSize;
        case Type::Bye: return ByeMsg::kSize;
        case Type::Ack: return 0;
    }
    return 0;
}

void putHeader(Writer &w, const Header &h) {
    w.u16(kMagic);
    w.u8(h.major);
    w.u8(h.minor);
    w.u8((uint8_t)h.type);
    w.u8(h.flags);
    w.u16(h.len);
    w.u32(h.session);
    w.u16(h.epoch);
    w.u16(h.seq);
    w.u16(h.ack);
    w.u16(h.rel);
    w.u32(h.tick);
}

Decode decodeHeader(const uint8_t *d, size_t n, Header *h) {
    if (!d || n < kHeaderLen) return Decode::Short;
    if (n > kMaxPacket) return Decode::TooLong;
    Reader r(d, n);
    if (r.u16() != kMagic) return Decode::BadMagic;
    h->major = r.u8();
    h->minor = r.u8();
    // Minor versions only add optional trailing fields; a different major is refused.
    if (h->major != kProtoMajor) return Decode::BadVersion;
    const uint8_t type = r.u8();
    h->flags = r.u8();
    h->len = r.u16();
    h->session = r.u32();
    h->epoch = r.u16();
    h->seq = r.u16();
    h->ack = r.u16();
    h->rel = r.u16();
    h->tick = r.u32();
    if ((size_t)h->len != n - kHeaderLen) return Decode::BadLength;
    if (type == 0 || type > kTypeMax) return Decode::UnknownType;
    h->type = (Type)type;
    if (h->len < payloadSize(h->type)) return Decode::BadPayload;
    return Decode::Ok;
}

void Hello::put(Writer &w) const {
    w.u32(game_id);
    w.u16(config_ver);
    w.u32(config_hash);
    w.u16(caps);
    w.u32(nonce);
    w.bytes(fw, sizeof(fw));
}
bool Hello::get(Reader &r) {
    game_id = r.u32();
    config_ver = r.u16();
    config_hash = r.u32();
    caps = r.u16();
    nonce = r.u32();
    r.bytes(fw, sizeof(fw));
    fw[sizeof(fw) - 1] = 0;
    return r.ok();
}

void InviteReply::put(Writer &w) const {
    w.u8(accept);
    w.u8((uint8_t)reason);
    hello.put(w);
}
bool InviteReply::get(Reader &r) {
    accept = r.u8();
    reason = (Reject)r.u8();
    return hello.get(r) && r.ok();
}

void Ping::put(Writer &w) const {
    w.u32(t0);
    w.u32(horizon);
    w.u16(rel_upto);
}
bool Ping::get(Reader &r) {
    t0 = r.u32();
    horizon = r.u32();
    rel_upto = r.u16();
    return r.ok();
}

void Pong::put(Writer &w) const {
    w.u32(t0);
    w.u32(t1);
}
bool Pong::get(Reader &r) {
    t0 = r.u32();
    t1 = r.u32();
    return r.ok();
}

void StateMsg::put(Writer &w) const {
    w.u8(phase);
    w.u8(reason);
    w.u8(ready);
    w.u8(level);
    w.u8(segment);
    w.u8(first);
    w.u8(swap);
    w.u8(cleared);
    w.u8(clears);
    w.u8(progress[0]);
    w.u8(progress[1]);
    w.u16(attempt);
    w.i16(base);
    w.u32(start);
    w.i16(charge);
    w.u16(next_ball);
    w.u16(results);
    w.u8(outcome);
    w.u8(nevents);
    w.u32(confirmed);
    w.u32(hash);
    w.u32(clear_ms);
}
bool StateMsg::get(Reader &r) {
    phase = r.u8();
    reason = r.u8();
    ready = r.u8();
    level = r.u8();
    segment = r.u8();
    first = r.u8();
    swap = r.u8();
    cleared = r.u8();
    clears = r.u8();
    progress[0] = r.u8();
    progress[1] = r.u8();
    attempt = r.u16();
    base = r.i16();
    start = r.u32();
    charge = r.i16();
    next_ball = r.u16();
    results = r.u16();
    outcome = r.u8();
    nevents = r.u8();
    confirmed = r.u32();
    hash = r.u32();
    clear_ms = r.u32();
    return r.ok();
}

void RunMsg::put(Writer &w) const {
    w.u16(epoch);
    w.u8(level);
    w.u8(segment);
    w.u8(first);
    w.u8(reason);
    w.u16(attempt);
    w.i16(base);
}
bool RunMsg::get(Reader &r) {
    epoch = r.u16();
    level = r.u8();
    segment = r.u8();
    first = r.u8();
    reason = r.u8();
    attempt = r.u16();
    base = r.i16();
    return r.ok();
}

void ReadyMsg::put(Writer &w) const { w.u16(epoch); }
bool ReadyMsg::get(Reader &r) {
    epoch = r.u16();
    return r.ok();
}

void CommitMsg::put(Writer &w) const {
    w.u16(epoch);
    w.u32(start);
}
bool CommitMsg::get(Reader &r) {
    epoch = r.u16();
    start = r.u32();
    return r.ok();
}

void InputMsg::put(Writer &w) const {
    w.u8(kind);
    w.u16(epoch);
    w.u16(id);
    w.u32(tick);
    w.i16(arg);
}
bool InputMsg::get(Reader &r) {
    kind = r.u8();
    epoch = r.u16();
    id = r.u16();
    tick = r.u32();
    arg = r.i16();
    return r.ok();
}

void ByeMsg::put(Writer &w) const { w.u8(reason); }
bool ByeMsg::get(Reader &r) {
    reason = r.u8();
    return r.ok();
}

uint32_t fnv1a(const uint8_t *d, size_t n, uint32_t h) {
    for (size_t i = 0; i < n; ++i) {
        h ^= d[i];
        h *= 16777619u;
    }
    return h;
}

}  // namespace coop
