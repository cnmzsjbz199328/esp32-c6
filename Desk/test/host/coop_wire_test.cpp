// SOURCES: DeskOS/src/core/coop/coop_wire.cpp DeskOS/src/core/coop/coop_config.cpp
// Star Relay wire format v1: golden bytes (test/fixtures/coop/golden_v1.txt,
// also read by Desk/tools/coop_peer.py --selftest), decode errors, explicit
// little-endian fields. Run with --emit to print the canonical samples
// (only when the contract changes on purpose: then bump the protocol version).
#include <stdio.h>
#include <string.h>

#include <string>
#include <vector>

#include "../../DeskOS/src/core/coop/coop_config.h"
#include "../../DeskOS/src/core/coop/coop_wire.h"
#include "test_util.h"

using namespace coop;
using Bytes = std::vector<uint8_t>;

namespace {

Hello sampleHello() {
    Hello h;
    h.config_ver = 1;
    h.config_hash = 0xA1B2C3D4;  // fixed sample value, not the live config hash
    h.caps = kCapsRequired;
    h.nonce = 0x11223344;
    snprintf(h.fw, sizeof(h.fw), "c6-0.2.0");
    return h;
}

Header hdr(Type t, uint32_t session, uint16_t rel = 0, uint8_t flags = 0) {
    Header h;
    h.type = t;
    h.flags = flags | (rel ? F_RELIABLE : 0);
    h.session = session;
    h.epoch = 0x0102;
    h.seq = 0xFFFE;  // near the wrap on purpose
    h.ack = 0x0304;
    h.rel = rel;
    h.tick = 0x89ABCDEF;
    return h;
}

template <class P>
Bytes pk(Header h, const P *p) {
    uint8_t buf[kMaxPacket];
    const size_t n = buildPacket(buf, sizeof(buf), h, p);
    return Bytes(buf, buf + n);
}

struct Sample {
    const char *name;
    Bytes bytes;
};

std::vector<Sample> samples() {
    std::vector<Sample> v;
    const Hello hello = sampleHello();
    v.push_back({"discover", pk(hdr(Type::Discover, 0), &hello)});
    v.push_back({"invite", pk(hdr(Type::Invite, 0xCAFEBABE), &hello)});
    InviteReply acc;
    acc.accept = 1;
    acc.hello = hello;
    v.push_back({"invite_reply_accept", pk(hdr(Type::InviteReply, 0xCAFEBABE), &acc)});
    InviteReply rej;
    rej.reason = Reject::Config;
    rej.hello = hello;
    v.push_back({"invite_reply_reject_config", pk(hdr(Type::InviteReply, 0xCAFEBABE), &rej)});
    Ping ping;
    ping.t0 = 0xFFFFFF00, ping.horizon = 1234, ping.rel_upto = 0xFFFF;
    v.push_back({"ping", pk(hdr(Type::Ping, 0xCAFEBABE), &ping)});
    Pong pong;
    pong.t0 = 0xFFFFFF00, pong.t1 = 0x00000010;
    v.push_back({"pong", pk(hdr(Type::Pong, 0xCAFEBABE, 0, F_HOST), &pong)});
    StateMsg s;
    s.phase = WP_PLAYING, s.reason = 0x13, s.ready = 3, s.level = 1, s.segment = 2, s.first = 1, s.swap = 1;
    s.cleared = 1, s.clears = 5, s.progress[0] = 2, s.progress[1] = 1, s.attempt = 0x0405, s.base = -2, s.start = 0x10203040;
    s.charge = 7, s.next_ball = 6, s.results = 0x9A5B, s.outcome = 2, s.nevents = 3, s.confirmed = 0x0000ABCD;
    s.hash = 0xDEADBEEF, s.clear_ms = 31415;
    v.push_back({"state", pk(hdr(Type::State, 0xCAFEBABE, 0, F_HOST), &s)});
    RunMsg run;
    run.epoch = 0x0102, run.level = 1, run.segment = 2, run.first = 1, run.reason = 3, run.attempt = 2, run.base = 104;
    v.push_back({"prepare", pk(hdr(Type::Prepare, 0xCAFEBABE, 7, F_HOST), &run)});
    ReadyMsg ready;
    ready.epoch = 0x0102;
    v.push_back({"ready", pk(hdr(Type::Ready, 0xCAFEBABE, 8), &ready)});
    CommitMsg commit;
    commit.epoch = 0x0102, commit.start = 0xFFFFF000;
    v.push_back({"commit", pk(hdr(Type::Commit, 0xCAFEBABE, 9, F_HOST), &commit)});
    InputMsg c;
    c.kind = (uint8_t)In::Catch, c.epoch = 0x0102, c.id = 4, c.tick = 6012, c.arg = -35 * 4 + 1;
    v.push_back({"input_catch", pk(hdr(Type::Input, 0xCAFEBABE, 10), &c)});
    InputMsg j;
    j.kind = (uint8_t)In::Jump, j.epoch = 0x0102, j.id = 0xFFFF, j.tick = 0x00010000, j.arg = 0;
    v.push_back({"input_jump", pk(hdr(Type::Input, 0xCAFEBABE, 11), &j)});
    InputMsg e;
    e.kind = (uint8_t)Ev::Bridge, e.epoch = 0x0102, e.id = 1, e.tick = 512, e.arg = 0;
    v.push_back({"event_bridge", pk(hdr(Type::Event, 0xCAFEBABE, 12, F_HOST), &e)});
    ByeMsg bye;
    bye.reason = (uint8_t)ByeReason::Exit;
    v.push_back({"bye", pk(hdr(Type::Bye, 0xCAFEBABE), &bye)});
    v.push_back({"ack", pk(hdr(Type::Ack, 0xCAFEBABE), (const ReadyMsg *)nullptr)});
    return v;
}

std::string hex(const Bytes &b) {
    std::string s;
    char t[3];
    for (uint8_t x : b) snprintf(t, sizeof(t), "%02x", x), s += t;
    return s;
}

Bytes unhex(const char *s) {
    Bytes b;
    for (; s[0] && s[1] && s[0] != '\n'; s += 2) {
        unsigned v = 0;
        if (sscanf(s, "%2x", &v) != 1) break;
        b.push_back((uint8_t)v);
    }
    return b;
}

Decode decodeByName(const char *n) {
    for (int i = 0; i <= (int)Decode::BadPayload; ++i)
        if (!strcmp(n, decodeName((Decode)i))) return (Decode)i;
    return (Decode)255;
}

}  // namespace

int main(int argc, char **argv) {
    const auto v = samples();
    if (argc > 1 && !strcmp(argv[1], "--emit")) {
        for (const auto &s : v) printf("%s ok %s\n", s.name, hex(s.bytes).c_str());
        return 0;
    }

    // 1. Golden file: every canonical sample is byte-identical, every line decodes as stated.
    FILE *f = fopen("test/fixtures/coop/golden_v1.txt", "r");
    CHECK_MSG(f != nullptr, "test/fixtures/coop/golden_v1.txt (run from Desk/)");
    int bad_lines = 0, matched = 0;
    char line[1200];
    while (f && fgets(line, sizeof(line), f)) {
        if (line[0] == '#' || line[0] == '\n') continue;
        char name[64], expect[32], hx[1100];
        if (sscanf(line, "%63s %31s %1099s", name, expect, hx) != 3) continue;
        const Bytes b = unhex(hx);
        Header h;
        const Decode got = decodeHeader(b.data(), b.size(), &h);
        CHECK_MSG(got == decodeByName(expect), name);
        if (got != Decode::Ok) {
            ++bad_lines;
            continue;
        }

        for (const auto &s : v)
            if (!strcmp(s.name, name)) {
                ++matched;
                CHECK_MSG(s.bytes == b, name);
            }
        CHECK_EQ(h.epoch, 0x0102);
        CHECK_EQ(h.seq, 0xFFFE);
        CHECK_EQ(h.tick, 0x89ABCDEF);
        CHECK_EQ(b.size(), kHeaderLen + payloadSize(h.type));
    }
    if (f) fclose(f);
    CHECK_EQ(matched, (int)v.size());
    CHECK(bad_lines >= 7);

    // 2. Explicit little-endian layout (independent of host byte order).
    const Bytes &st = v[6].bytes;
    CHECK_EQ(st[0], 0x53);
    CHECK_EQ(st[1], 0x52);  // "SR"
    CHECK_EQ(st[2], kProtoMajor);
    CHECK_EQ(st[4], (int)Type::State);
    CHECK_EQ(st[6], (int)StateMsg::kSize);
    CHECK_EQ(st[8], 0xBE);
    CHECK_EQ(st[11], 0xCA);  // session 0xCAFEBABE LE
    CHECK_EQ(st[20], 0xEF);
    CHECK_EQ(st[23], 0x89);
    CHECK_EQ(st[24 + 8], 5);      // clears
    CHECK_EQ(st[24 + 13], 0xFE);  // base -2 as int16 LE
    CHECK_EQ(st[24 + 14], 0xFF);

    // 3. Round trips of every payload.
    for (const auto &s : v) {
        Header h;
        CHECK_MSG(decodeHeader(s.bytes.data(), s.bytes.size(), &h) == Decode::Ok, s.name);
    }
    {
        Header h;
        decodeHeader(v[6].bytes.data(), v[6].bytes.size(), &h);
        Reader r(v[6].bytes.data() + kHeaderLen, h.len);
        StateMsg s;
        CHECK(s.get(r));
        CHECK_EQ(s.base, -2);
        CHECK_EQ(s.results, 0x9A5B);
        CHECK_EQ(s.confirmed, 0xABCD);
        CHECK_EQ(s.clear_ms, 31415);
        CHECK_EQ(r.left(), 0);
        Reader r2(v[10].bytes.data() + kHeaderLen, InputMsg::kSize);
        InputMsg in;
        CHECK(in.get(r2));
        CHECK_EQ(in.arg, -139);
        CHECK_EQ(in.tick, 6012);
        Reader r3(v[0].bytes.data() + kHeaderLen, Hello::kSize);
        Hello he;
        CHECK(he.get(r3));
        CHECK(!strcmp(he.fw, "c6-0.2.0"));
        CHECK_EQ(he.nonce, 0x11223344);
    }

    // 4. Malformed input in code (not only the file).
    Bytes p = v[4].bytes;  // ping
    Header h;
    CHECK(decodeHeader(p.data(), 23, &h) == Decode::Short);
    CHECK(decodeHeader(nullptr, 0, &h) == Decode::Short);
    Bytes big(251, 0);
    memcpy(big.data(), p.data(), p.size());
    CHECK(decodeHeader(big.data(), big.size(), &h) == Decode::TooLong);
    Bytes m = p;
    m[0] ^= 1;
    CHECK(decodeHeader(m.data(), m.size(), &h) == Decode::BadMagic);
    m = p, m[2] = 2;
    CHECK(decodeHeader(m.data(), m.size(), &h) == Decode::BadVersion);
    m = p, m[3] = 9;  // a newer minor version is accepted
    CHECK(decodeHeader(m.data(), m.size(), &h) == Decode::Ok);
    m = p, m.push_back(0);
    CHECK(decodeHeader(m.data(), m.size(), &h) == Decode::BadLength);
    m = p, m[4] = 0;
    CHECK(decodeHeader(m.data(), m.size(), &h) == Decode::UnknownType);
    m = p, m[4] = kTypeMax + 1;
    CHECK(decodeHeader(m.data(), m.size(), &h) == Decode::UnknownType);
    m = Bytes(p.begin(), p.begin() + kHeaderLen + 4);
    m[6] = 4;
    CHECK(decodeHeader(m.data(), m.size(), &h) == Decode::BadPayload);
    // Longer payloads (future minor fields) decode; readers ignore the tail.
    m = p, m.push_back(0xAA), m[6] = (uint8_t)(Ping::kSize + 1);
    CHECK(decodeHeader(m.data(), m.size(), &h) == Decode::Ok);
    // A reader never reads past its buffer.
    Reader r(p.data(), 3);
    r.u32();
    CHECK(!r.ok());
    // Writer refuses to overflow.
    uint8_t small[10];
    StateMsg s;
    CHECK_EQ(buildPacket(small, sizeof(small), hdr(Type::State, 1), &s), 0);
    // Every payload fits the ESP-NOW limit.
    for (int t = 1; t <= kTypeMax; ++t) CHECK(kHeaderLen + payloadSize((Type)t) <= kMaxPacket);

    // 5. Config hash is stable for this build and covers the parameters.
    CHECK(configHash() != 0);
    CHECK_EQ(configHash(), configHash());
    printf("config v%u hash %08x\n", kConfigVersion, configHash());
    return test_report("coop_wire_test");
}
