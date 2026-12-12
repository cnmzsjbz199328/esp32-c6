#include "../../DeskOS/src/core/timer.h"
#include "test_util.h"
#include "../../DeskOS/src/core/timer_record.h"
#include <type_traits>
int main() {
    using T = desk::Timer;
    T t;
    t.config = {10, 2, 1, 3, 2, true};
    t.select(false);
    CHECK(t.state() == T::State::Idle);
    CHECK_EQ(t.remaining(999), 10000000);
    t.toggle(100);
    CHECK_EQ(t.remaining(1000100), 9000000);
    t.toggle(1000100);
    CHECK(t.state() == T::State::Paused);
    CHECK_EQ(t.remaining(9000000000), 9000000);
    t.toggle(9000000000);
    CHECK(!t.tick(9008999999));
    CHECK(t.tick(9009000000));
    CHECK(!t.tick(9009000001));
    CHECK(t.state() == T::State::Alarm);
    t.acknowledge(9009000002);
    CHECK(t.state() == T::State::Idle);
    t.select(true); t.toggle(0);
    CHECK(t.tick(2000000));
    CHECK_EQ(t.completed(), 1);
    t.acknowledge(2000000);
    CHECK(t.phase() == T::Phase::ShortBreak);
    CHECK(t.state() == T::State::Running);
    CHECK(t.tick(3000000)); t.acknowledge(3000000);
    CHECK(t.phase() == T::Phase::Focus);
    CHECK(t.tick(5000000)); t.acknowledge(5000000);
    CHECK(t.phase() == T::Phase::LongBreak);
    CHECK_EQ(t.completed(), 2);
    t.config.auto_next = false;
    CHECK(t.tick(8000000)); t.acknowledge(8000000);
    CHECK(t.state() == T::State::Paused);
    t.cancel(); CHECK_EQ(t.completed(), 0);
    CHECK(t.phase() == T::Phase::Focus);
    t.toggle(10);
    auto s = t.snapshot(1000010);
    T restored; restored.config = t.config;
    CHECK(restored.restore(s, 100, 500000, true));
    CHECK_EQ(restored.remaining(100), 500000);
    CHECK(restored.tick(500100));
    CHECK_EQ(restored.completed(), 1);
    CHECK(restored.restore(s, 0, 999999999, false));
    CHECK(restored.state() == T::State::Paused);
    CHECK_EQ(restored.remaining(99999999999ULL), 1000000);
    CHECK(restored.restore(s, 0, 2000000, true));
    CHECK(restored.state() == T::State::Alarm);
    s.phase = 4; CHECK(!restored.restore(s, 0, 0, true));
    s.phase = 0; s.state = 4; CHECK(!restored.restore(s, 0, 0, true));
    s.state = 1; s.remaining_us = 86400000001ULL;
    CHECK(!restored.restore(s, 0, 0, false));
    // Wall-clock jumps cannot change a model that accepts monotonic time only.
    t.select(false); t.toggle(123);
    int64_t wall = 9999999999LL;
    wall -= 20000000000LL; (void)wall;
    CHECK_EQ(t.remaining(1000123), 9000000);
    t.cancel(); CHECK(t.state() == T::State::Idle);
    // A pause command exactly at the deadline must not leave a zero paused timer.
    t.select(false); t.toggle(0); t.toggle(10000000);
    CHECK(t.state() == T::State::Idle);
    CHECK_EQ(t.remaining(10000000), 10000000);
    // New configuration changes the next phase, never the current deadline.
    t.select(true); t.toggle(0); t.config.short_s = 7;
    CHECK_EQ(t.remaining(1000000), 1000000);
    CHECK(t.tick(2000000)); t.acknowledge(2000000);
    CHECK_EQ(t.remaining(2000000), 7000000);
    CHECK_EQ(t.total(), 7000000); // short break, unaffected by remaining time
    t.select(false); CHECK_EQ(t.total(), 10000000);
    t.toggle(0); CHECK_EQ(t.total(), 10000000);
    t.toggle(1000000); CHECK_EQ(t.total(), 10000000);
    t.select(true); CHECK_EQ(t.total(), 2000000);
    t.toggle(0); t.tick(2000000); t.acknowledge(2000000);
    CHECK_EQ(t.total(), 7000000);
    T fixed; fixed.config.countdown_s = 10; fixed.select(false); fixed.toggle(0);
    fixed.config.countdown_s = 100;
    CHECK_EQ(fixed.remaining(2000000), 8000000); CHECK_EQ(fixed.total(), 10000000);
    fixed.toggle(2000000); fixed.config.countdown_s = 5;
    CHECK_EQ(fixed.total(), 10000000); CHECK_EQ(fixed.remaining(3000000), 8000000);
    auto snap = fixed.snapshot(3000000);
    T copy; copy.config.countdown_s = 5;
    CHECK(copy.restore(snap, 0, 0, false)); CHECK_EQ(copy.total(), 10000000);
    copy.toggle(0); CHECK_EQ(copy.total(), 10000000);
    CHECK(copy.tick(8000000)); copy.acknowledge(8000000); CHECK_EQ(copy.total(), 5000000);
    fixed.cancel(); CHECK_EQ(fixed.total(), 5000000);
    // Legacy snapshots reconstruct a safe denominator; new snapshots retain it exactly.
    snap.total_us = 0; CHECK(copy.restore(snap, 0, 0, false)); CHECK_EQ(copy.total(), 8000000);
    snap.total_us = 1; CHECK(!copy.restore(snap, 0, 0, false));
    static_assert(std::is_trivial<T::Snapshot>::value, "RTC snapshot must remain POD");
    static_assert(std::is_trivial<desk::timer_record::Record>::value, "RTC record must remain POD");
    using namespace desk::timer_record;
    LegacyRecord old{}; old.magic=0x54494d32; old.rtc_us=123;
    old.snapshot={8000000,2,0,2}; old.flags=1; old.checksum=3402322197u;
    Record migrated{}; CHECK(migrate(old,&migrated)); CHECK(valid(migrated));
    CHECK_EQ(migrated.snapshot.remaining_us,8000000); CHECK_EQ(migrated.snapshot.total_us,0);
    CHECK_EQ(migrated.flags,1); CHECK_EQ(migrated.rtc_us,123);
    migrated.snapshot.total_us=10000000; migrated.checksum=checksum(migrated);
    CHECK(valid(migrated)); ++migrated.snapshot.total_us; CHECK(!valid(migrated));
    ++old.snapshot.remaining_us; CHECK(!migrate(old,&migrated));
    return test_report("timer_test");
}
