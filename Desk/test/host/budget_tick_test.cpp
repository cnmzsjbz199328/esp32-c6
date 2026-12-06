#include "../../DeskOS/src/core/budget_tick.h"
#include "test_util.h"
#include <initializer_list>
int main() {
    // Check the real expiry bound across every sub-tick phase, including
    // preemption between capturing the tick and reading the precise clock.
    for (int phase = 0; phase < 1000; ++phase) {
        for (int interrupted_us : {0, 99, 1001, 20000}) {
            const uint32_t tick = 0xfffffff0u;
            const int64_t remaining = 250000 - interrupted_us;
            const uint32_t deadline = desk::budgetTick(tick, remaining);
            const int64_t expiry_us = (uint32_t)(deadline - tick) * 1000LL - phase;
            CHECK(expiry_us <= 250000);
            CHECK(!desk::budgetTickExpired(deadline - 1, deadline));
            CHECK(desk::budgetTickExpired(deadline, deadline));
        }
    }
    CHECK(desk::budgetTickExpired(1, desk::budgetTick(1, 500)));
    CHECK(desk::budgetTickExpired(1, desk::budgetTick(1, -100)));
    return test_report("budget_tick_test");
}
