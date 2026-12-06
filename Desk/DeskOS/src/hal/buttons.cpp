#include "buttons.h"

#include <Arduino.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/task.h>

#include "board.h"

namespace hal {

namespace {
constexpr uint32_t kPollMs = 5;
constexpr uint32_t kDebounceMs = 25;
QueueHandle_t s_q = nullptr;
struct Measure { uint8_t key; uint16_t period, count; uint32_t requested, id; };
QueueHandle_t s_measure = nullptr;
volatile bool s_stable[2] = {false, false};
bool s_boot_held[2] = {false, false};
const int kPins[2] = {DESK_BTN_PLUS, DESK_BTN_BOOT};

void task(void *) {
    bool raw[2] = {false, false};
    uint32_t changed_at[2] = {0, 0};
    Measure pulse = {};
    uint32_t due = 0, started = 0, queued = 0, dropped = 0;
    auto report = [&](const char *why, uint32_t now) {
        Serial.printf("[I] %c %u %u %u %u %u %u\n", why[0] == 's' ? 'S' : 'C',
                      (unsigned)pulse.id, (unsigned)started, (unsigned)now, (unsigned)queued,
                      (unsigned)dropped, (unsigned)pulse.count);
    };
    for (;;) {
        const uint32_t now = millis();
        Measure cmd;
        while (xQueueReceive(s_measure, &cmd, 0) == pdTRUE) {
            if (pulse.count) report("stopped", now);
            pulse = cmd;
            queued = dropped = 0;
            started = cmd.requested;
            due = started + 50;
        }
        while (pulse.count && (int32_t)(now - due) >= 0) {
            // Reserve both edges together; never deliver a down without its up.
            if (uxQueueSpacesAvailable(s_q) >= 2) {
                BtnEdge down{pulse.key, true, true, due, pulse.id};
                BtnEdge up{pulse.key, false, true, due, pulse.id};
                if (xQueueSend(s_q, &down, 0) == pdTRUE && xQueueSend(s_q, &up, 0) == pdTRUE) ++queued;
                else ++dropped;
            } else ++dropped;
            due += pulse.period;
            if (!--pulse.count) report("completed", now);
        }
        for (int k = 0; k < 2; ++k) {
            const bool down = digitalRead(kPins[k]) == LOW;
            if (down != raw[k]) {
                raw[k] = down;
                changed_at[k] = now;
            }
            if (raw[k] != s_stable[k] && now - changed_at[k] >= kDebounceMs) {
                s_stable[k] = raw[k];
                BtnEdge e{(uint8_t)k, raw[k], false, changed_at[k]};
                xQueueSend(s_q, &e, 0);
            }
        }
        vTaskDelay(pdMS_TO_TICKS(kPollMs));
    }
}
}  // namespace

void buttonsBegin() {
    pinMode(DESK_BTN_PLUS, INPUT_PULLUP);
    pinMode(DESK_BTN_BOOT, INPUT_PULLUP);
    delay(2);
    for (int k = 0; k < 2; ++k) {
        s_boot_held[k] = digitalRead(kPins[k]) == LOW;
        s_stable[k] = s_boot_held[k];
    }
    s_q = xQueueCreate(24, sizeof(BtnEdge));
    s_measure = xQueueCreate(4, sizeof(Measure));
    xTaskCreate(task, "buttons", 3072, nullptr, 3, nullptr);
}

bool buttonsPop(BtnEdge *e) { return s_q && xQueueReceive(s_q, e, 0) == pdTRUE; }

void buttonsInject(uint8_t key, bool down) {
    if (!s_q || key > 1) return;
    BtnEdge e{key, down, true, millis()};
    xQueueSend(s_q, &e, pdMS_TO_TICKS(20));
}

bool buttonRawHeld(uint8_t key) { return key < 2 && s_stable[key]; }
bool buttonsMeasure(uint8_t key, uint16_t period_ms, uint16_t count, uint32_t measurement) {
    if (!s_measure || key > 1 || period_ms < 20 || period_ms > 1000 || count < 1 || count > 400) return false;
    Measure cmd{key, period_ms, count, millis(), measurement};
    return xQueueSend(s_measure, &cmd, 0) == pdTRUE;
}
bool buttonsMeasureStop() {
    Measure cmd{0, 0, 0, millis(), 0};
    return s_measure && xQueueSend(s_measure, &cmd, 0) == pdTRUE;
}
bool buttonsHeldAtBoot(uint8_t key) { return key < 2 && s_boot_held[key]; }

}  // namespace hal
