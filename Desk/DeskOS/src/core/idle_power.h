// Pure inactivity policy. Durations are short enough for signed millis wrap handling.
#pragma once
#include <stdint.h>
namespace desk {
enum class IdleStage : uint8_t { Awake, ScreenWarning, ScreenOff, SleepWarning, Sleep };
inline IdleStage idleStage(uint32_t now, uint32_t input, uint16_t off_s, bool inhibit_sleep) {
    const int32_t elapsed = (int32_t)(now - input);
    if (!off_s || elapsed < 0) return IdleStage::Awake;
    const uint32_t off = (uint32_t)off_s * 1000;
    const uint32_t age = (uint32_t)elapsed;
    if (age < off) return age + 5000 >= off ? IdleStage::ScreenWarning : IdleStage::Awake;
    if (inhibit_sleep) return IdleStage::ScreenOff;
    if (age >= off + 1800000) return IdleStage::Sleep;
    return age >= off + 1790000 ? IdleStage::SleepWarning : IdleStage::ScreenOff;
}
}
