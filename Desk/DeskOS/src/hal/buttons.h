// Button sampling task: polls BOOT/PLUS every 5 ms, debounces (25 ms stable)
// and queues timestamped edges. The timestamp is the first poll that saw the
// change, so a busy loop task does not stretch presses. Serial/HTTP key
// injection goes through the same queue ("same input path" rule).
#pragma once

#include <stdint.h>

namespace hal {

enum : uint8_t { KEY_A = 0, KEY_B = 1 };  // A = PLUS (GPIO18), B = BOOT (GPIO9)

struct BtnEdge {
    uint8_t key;
    bool down;
    bool injected;
    uint32_t t_ms;
    uint32_t measurement = 0;
};

void buttonsBegin();
bool buttonsPop(BtnEdge *e);
void buttonsInject(uint8_t key, bool down);
// Test-only timed clicks, produced by the input task. Scheduled timestamps
// include input-task delay and loop queueing in the latency measurement.
bool buttonsMeasure(uint8_t key, uint16_t period_ms, uint16_t count, uint32_t measurement);
bool buttonsMeasureStop();
bool buttonRawHeld(uint8_t key);   // debounced physical state
bool buttonsHeldAtBoot(uint8_t key);  // sampled in buttonsBegin()

}  // namespace hal
