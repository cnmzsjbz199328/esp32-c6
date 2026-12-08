// Conservative 1 kHz deadline projection; unsigned tick wrap is intentional.
#pragma once
#include <stdint.h>
namespace desk {
inline uint32_t budgetTick(uint32_t tick_before_clock_read, int64_t remaining_us) {
    return tick_before_clock_read + (remaining_us > 1000 ? (uint32_t)(remaining_us / 1000 - 1) : 0u);
}
inline bool budgetTickExpired(uint32_t tick, uint32_t deadline) {
    return (int32_t)(tick - deadline) >= 0;
}
}
