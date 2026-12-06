#include "bus.h"

#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include <string.h>

namespace sys {

namespace {
QueueHandle_t s_q = nullptr;
SemaphoreHandle_t s_stop_mu = nullptr;   // one stop request at a time
SemaphoreHandle_t s_status_mu = nullptr;
volatile uint32_t s_stop_req = 0, s_stop_done = 0;
char s_stop_id[41];
DeviceStatus s_status;
}  // namespace

void busBegin() {
    s_q = xQueueCreate(16, sizeof(Message));
    s_stop_mu = xSemaphoreCreateMutex();
    s_status_mu = xSemaphoreCreateMutex();
    memset(&s_status, 0, sizeof(s_status));
}

bool busPost(Cmd cmd, const char *arg) {
    if (!s_q) return false;
    Message m;
    m.cmd = cmd;
    m.arg[0] = 0;
    if (arg) {
        strncpy(m.arg, arg, sizeof(m.arg) - 1);
        m.arg[sizeof(m.arg) - 1] = 0;
    }
    return xQueueSend(s_q, &m, pdMS_TO_TICKS(50)) == pdTRUE;
}

bool busPop(Message *m) { return s_q && xQueueReceive(s_q, m, 0) == pdTRUE; }

bool busRequestStopApp(const char *id, uint32_t timeout_ms) {
    if (xSemaphoreTake(s_stop_mu, pdMS_TO_TICKS(timeout_ms)) != pdTRUE) return false;
    strncpy(s_stop_id, id, sizeof(s_stop_id) - 1);
    s_stop_id[sizeof(s_stop_id) - 1] = 0;
    const uint32_t my = s_stop_req + 1;
    s_stop_req = my;
    const TickType_t t0 = xTaskGetTickCount();
    bool ok = false;
    while ((xTaskGetTickCount() - t0) < pdMS_TO_TICKS(timeout_ms)) {
        if (s_stop_done == my) {
            ok = true;
            break;
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    xSemaphoreGive(s_stop_mu);
    return ok;
}

bool busPendingStop(char id_out[41]) {
    if (s_stop_req == s_stop_done) return false;
    memcpy(id_out, s_stop_id, 41);
    return true;
}

void busStopDone() { s_stop_done = s_stop_req; }

void statusPut(const DeviceStatus &s) {
    xSemaphoreTake(s_status_mu, portMAX_DELAY);
    char timer[sizeof(s_status.timer_json)];
    memcpy(timer, s_status.timer_json, sizeof(timer));
    s_status = s;
    if (!s.timer_json[0]) memcpy(s_status.timer_json, timer, sizeof(timer));
    xSemaphoreGive(s_status_mu);
}

DeviceStatus statusGet() {
    xSemaphoreTake(s_status_mu, portMAX_DELAY);
    DeviceStatus s = s_status;
    xSemaphoreGive(s_status_mu);
    return s;
}

}  // namespace sys
