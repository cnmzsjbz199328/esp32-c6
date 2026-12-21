#include "ota.h"

#include <Arduino.h>
#include <esp_ota_ops.h>
#include <string.h>

#include "appsvc.h"

// Arduino otherwise confirms pending images inside initArduino(), before setup.
// Keep the bootloader rollback window open until DeskOS explicitly confirms.
extern "C" bool verifyRollbackLater() { return true; }

namespace sys {
namespace {
volatile bool s_busy = false;

const char *stateName(esp_ota_img_states_t s) {
    switch (s) {
        case ESP_OTA_IMG_NEW: return "new";
        case ESP_OTA_IMG_PENDING_VERIFY: return "pending";
        case ESP_OTA_IMG_VALID: return "valid";
        case ESP_OTA_IMG_INVALID: return "invalid";
        case ESP_OTA_IMG_ABORTED: return "aborted";
        default: return "undefined";
    }
}
}  // namespace

OtaSession::~OtaSession() {
    if (open_) abort("session closed");
}

bool OtaSession::begin(size_t total, OtaResult *res) {
    res_ = res;
    total_ = total;
    t0_ = millis();
    const esp_partition_t *next = esp_ota_get_next_update_partition(nullptr);
    if (!next) return snprintf(res->msg, sizeof(res->msg), "no OTA slot available"), false;
    snprintf(res->slot, sizeof(res->slot), "%s", next->label);
    if (total < 4096 || total > next->size)
        return snprintf(res->msg, sizeof(res->msg), "image is %u bytes; the slot holds %u", (unsigned)total,
                        (unsigned)next->size), false;
    if (installBusy()) return snprintf(res->msg, sizeof(res->msg), "an app install is in progress"), false;
    esp_ota_handle_t h = 0;
    // Sequential writes erase sector by sector instead of the whole 2.5 MB slot up front.
    const esp_err_t e = esp_ota_begin(next, OTA_WITH_SEQUENTIAL_WRITES, &h);
    if (e != ESP_OK) return snprintf(res->msg, sizeof(res->msg), "ota begin failed: %s", esp_err_to_name(e)), false;
    handle_ = h;
    part_ = next;
    open_ = true;
    s_busy = true;
    Serial.printf("[OTA] receiving %u bytes into %s\n", (unsigned)total, next->label);
    return true;
}

bool OtaSession::write(const void *data, size_t n) {
    if (!open_) return false;
    const esp_err_t e = esp_ota_write((esp_ota_handle_t)handle_, data, n);
    if (e != ESP_OK) {
        snprintf(res_->msg, sizeof(res_->msg), "%s", e == ESP_ERR_OTA_VALIDATE_FAILED ? "not an ESP32 app image" : esp_err_to_name(e));
        abort(res_->msg);
        return false;
    }
    got_ += n;
    return true;
}

bool OtaSession::finish() {
    if (!open_) return false;
    open_ = false;
    struct Done {  // a failed finish frees the radio again; a good one restarts
        const OtaResult *r;
        ~Done() { if (!r->ok) s_busy = false; }
    } done{res_};
    res_->bytes = got_;
    if (got_ != total_) {
        esp_ota_abort((esp_ota_handle_t)handle_);
        snprintf(res_->msg, sizeof(res_->msg), "received %u of %u bytes", (unsigned)got_, (unsigned)total_);
        return false;
    }
    esp_err_t e = esp_ota_end((esp_ota_handle_t)handle_);  // checks the image (chip id, SHA-256)
    if (e != ESP_OK) {
        snprintf(res_->msg, sizeof(res_->msg), "image rejected: %s",
                 e == ESP_ERR_OTA_VALIDATE_FAILED ? "validation failed (wrong chip or corrupt)" : esp_err_to_name(e));
        Serial.printf("[OTA] %s\n", res_->msg);
        return false;
    }
    e = esp_ota_set_boot_partition(static_cast<const esp_partition_t *>(part_));
    if (e != ESP_OK) {
        snprintf(res_->msg, sizeof(res_->msg), "cannot select the new slot: %s", esp_err_to_name(e));
        return false;
    }
    res_->ms = millis() - t0_;
    res_->ok = true;
    snprintf(res_->msg, sizeof(res_->msg), "Restarting into %s; confirmed after 60 s of healthy running", res_->slot);
    Serial.printf("[OTA] wrote %u bytes to %s in %u ms, boot slot switched\n", (unsigned)got_, res_->slot,
                  (unsigned)res_->ms);
    return true;
}

void OtaSession::abort(const char *why) {
    if (!open_) return;
    open_ = false;
    s_busy = false;
    esp_ota_abort((esp_ota_handle_t)handle_);
    if (res_ && res_->msg[0] == 0) snprintf(res_->msg, sizeof(res_->msg), "%s", why);
    Serial.printf("[OTA] aborted after %u bytes: %s\n", (unsigned)got_, why);
}

bool otaBusy() { return s_busy; }

const char *otaRunningSlot() {
    const esp_partition_t *p = esp_ota_get_running_partition();
    return p ? p->label : "?";
}

const char *otaRunningState() {
    esp_ota_img_states_t s;
    if (esp_ota_get_state_partition(esp_ota_get_running_partition(), &s) != ESP_OK) return "undefined";
    return stateName(s);
}

void otaBootReport() {
    const esp_partition_t *bad = esp_ota_get_last_invalid_partition();
    Serial.printf("[OTA] running %s (%s)%s%s\n", otaRunningSlot(), otaRunningState(),
                  bad ? ", last invalid slot: " : "", bad ? bad->label : "");
}

void otaConfirmIfPending() {
    // The caller runs every frame. Reading the state maps the otadata flash page
    // and unmaps it again (a cache stop each time), so read it once per boot: it
    // only changes through this call or a new OTA, which reboots. 2026-12-15: an
    // IDF assert in spi_flash_munmap hit this per-frame read (cause undetermined).
    static bool s_checked = false;
    if (s_checked) return;
    s_checked = true;
    esp_ota_img_states_t s;
    if (esp_ota_get_state_partition(esp_ota_get_running_partition(), &s) == ESP_OK && s == ESP_OTA_IMG_PENDING_VERIFY) {
        const esp_err_t e = esp_ota_mark_app_valid_cancel_rollback();
        Serial.printf("[OTA] %s confirmed after healthy start: %s\n", otaRunningSlot(), esp_err_to_name(e));
    }
}

}  // namespace sys
