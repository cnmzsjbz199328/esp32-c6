#pragma once
#include "timer.h"
namespace desk { namespace timer_record {
// Plain POD with no initializer: startup must not overwrite retained RTC data.
struct Record {
    uint32_t magic;
    uint32_t checksum;
    uint64_t rtc_us;
    desk::Timer::Snapshot snapshot;
    uint8_t flags;
};
constexpr uint32_t magic = 0x54494d33;
struct LegacyRecord {
    uint32_t magic, checksum;
    uint64_t rtc_us;
    struct { uint64_t remaining_us; uint32_t completed; uint8_t phase, state; } snapshot;
    uint8_t flags;
};
inline uint32_t checksum(const Record &r, bool with_total = true) {
    uint32_t h = 2166136261u;
    auto add = [&h](uint64_t value, unsigned bytes) {
        for (unsigned i = 0; i < bytes; ++i) { h = (h ^ (uint8_t)value) * 16777619u; value >>= 8; }
    };
    add(r.rtc_us, 8); add(r.snapshot.remaining_us, 8); add(r.snapshot.completed, 4);
    add(r.snapshot.phase, 1); add(r.snapshot.state, 1); add(r.flags, 1);
    if (with_total) add(r.snapshot.total_us, 8);
    return h;
}
inline bool valid(const Record &r) { return r.magic == magic && r.checksum == checksum(r); }
// Old records contain no phase total. Reconstruct it from config/remaining once;
// all new checkpoints preserve the actual total, including after settings edits.
inline bool migrate(const LegacyRecord &old, Record *out) {
    Record r{};
    r.magic = magic; r.rtc_us = old.rtc_us; r.flags = old.flags;
    r.snapshot = {old.snapshot.remaining_us, old.snapshot.completed,
        old.snapshot.phase, old.snapshot.state, 0};
    if (old.magic != 0x54494d32 || old.checksum != checksum(r, false)) return false;
    r.checksum = checksum(r); *out = r; return true;
}
} } // namespace desk::timer_record
