#include "appsvc.h"

#include <Arduino.h>
#include <esp_heap_caps.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include <string.h>

#include "../app/host.h"
#include "builtin_pkgs.h"
#include "bus.h"
#include "settings.h"
#include "storage.h"

namespace sys {

namespace {
SemaphoreHandle_t s_mu = nullptr;  // one install/uninstall at a time
TaskHandle_t s_loop = nullptr;
portMUX_TYPE s_activity_mux = portMUX_INITIALIZER_UNLOCKED;
InstallActivity s_activity;

uint64_t freeFn(void *) { return fsFree(); }

// Make sure `id` is not running before its files are switched. On the loop
// task we can stop it directly; other tasks ask the loop and wait.
bool stopFn(const char *id, void *) {
    if (xTaskGetCurrentTaskHandle() == s_loop) {
        if (strcmp(app::activeId(), id) == 0) app::stop("being updated");
        return true;
    }
    return busRequestStopApp(id, 3000);
}
}  // namespace

void appsvcBegin(void *loop_task) {
    s_mu = xSemaphoreCreateMutex();
    s_loop = static_cast<TaskHandle_t>(loop_task);
}

InstallActivity installActivity() {
    portENTER_CRITICAL(&s_activity_mux);
    const InstallActivity copy = s_activity;
    portEXIT_CRITICAL(&s_activity_mux);
    return copy;
}

bool installBusy() {
    if (xSemaphoreTake(s_mu, 0) == pdTRUE) {
        xSemaphoreGive(s_mu);
        return false;
    }
    return true;
}

InstallSession::~InstallSession() {
    if (ins_) abort("session destroyed");
}

bool InstallSession::begin(const char *source, const uint8_t *expect_sha, InstallResult *res, uint32_t total) {
    res_ = res;
    *res_ = InstallResult();
    if (xSemaphoreTake(s_mu, pdMS_TO_TICKS(100)) != pdTRUE) {
        res_->err = desk::InstErr::Busy;
        snprintf(res_->msg, sizeof(res_->msg), "another install is in progress");
        return false;
    }
    locked_ = true;
    t0_ = millis();
    portENTER_CRITICAL(&s_activity_mux);
    s_activity.busy = true; s_activity.got = 0; s_activity.total = total;
    portEXIT_CRITICAL(&s_activity_mux);
    ins_ = new desk::Installer(kFsRoot);
    if (!ins_) {
        res_->err = desk::InstErr::Io;
        snprintf(res_->msg, sizeof(res_->msg), "out of memory");
        done(false);
        return false;
    }
    ins_->setFreeFn(freeFn, nullptr);
    ins_->setBeforeCommit(stopFn, nullptr);
    if (!ins_->begin(source, expect_sha)) {
        done(false);
        return false;
    }
    Serial.printf("[W] B %u\n", (unsigned)millis());
    Serial.printf("[STORE] receiving package (%s) t_ms=%u\n", source, (unsigned)millis());
    return true;
}

bool InstallSession::write(const void *data, size_t n) {
    if (!ins_) return false;
    if (ins_->write(data, n)) {
        const uint32_t got = ins_->received();
        portENTER_CRITICAL(&s_activity_mux);
        s_activity.got = got;
        portEXIT_CRITICAL(&s_activity_mux);
        return true;
    }
    done(false);
    return false;
}

uint32_t InstallSession::received() const { return ins_ ? ins_->received() : 0; }

bool InstallSession::finish() {
    if (!ins_) return false;
    const bool ok = ins_->finish();
    done(ok);
    return ok;
}

void InstallSession::abort(const char *why) {
    if (!ins_) return;
    ins_->abort(desk::InstErr::Aborted, why);
    done(false);
}

void InstallSession::done(bool ok) {
    if (ins_) {
        res_->ok = ok;
        res_->err = ins_->code();
        snprintf(res_->msg, sizeof(res_->msg), "%s", ok ? "installed" : ins_->error());
        const desk::Manifest &m = ins_->manifest();
        snprintf(res_->id, sizeof(res_->id), "%s", m.id);
        snprintf(res_->name, sizeof(res_->name), "%s", m.name);
        snprintf(res_->version, sizeof(res_->version), "%s", m.version);
        snprintf(res_->old_version, sizeof(res_->old_version), "%s", ins_->oldVersion());
        res_->replaced = ins_->replaced();
        res_->bytes = ins_->received();
        delete ins_;
        ins_ = nullptr;
    }
    portENTER_CRITICAL(&s_activity_mux);
    s_activity.busy = false; s_activity.last_ok = ok; ++s_activity.seq;
    portEXIT_CRITICAL(&s_activity_mux);
    res_->ms = millis() - t0_;
    Serial.printf("[W] E %u %u\n", (unsigned)millis(), ok ? 1u : 0u);
    Serial.printf("[STORE] install %s %s: %s %s (%u B, %u ms, heap free=%u min=%u) t_ms=%u\n", res_->id[0] ? res_->id : "?",
                  res_->version, ok ? "OK" : desk::instErrName(res_->err), ok ? "" : res_->msg, (unsigned)res_->bytes,
                  (unsigned)res_->ms, (unsigned)heap_caps_get_free_size(MALLOC_CAP_DEFAULT),
                  (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_DEFAULT), (unsigned)millis());
    if (ok) {
        // A failed earlier version may have left crash marks; a new install starts clean.
        appCrashClear(res_->id);
        busPost(Cmd::AppsChanged, res_->id);
    }
    if (locked_) {
        locked_ = false;
        xSemaphoreGive(s_mu);
    }
}

bool installBuffer(const uint8_t *data, size_t len, const char *source, InstallResult *res) {
    InstallSession s;
    if (!s.begin(source, nullptr, res, len)) return false;
    for (size_t off = 0; off < len; off += 1024) {
        if (!s.write(data + off, len - off < 1024 ? len - off : 1024)) return false;
    }
    return s.finish();
}

bool uninstallApp(const char *id, bool keep_data, char *err, size_t errlen) {
    if (xSemaphoreTake(s_mu, pdMS_TO_TICKS(2000)) != pdTRUE) {
        snprintf(err, errlen, "an install is in progress");
        return false;
    }
    const bool ok = desk::repoUninstall(kFsRoot, id, keep_data, stopFn, nullptr, err, errlen);
    xSemaphoreGive(s_mu);
    Serial.printf("[STORE] uninstall %s (%s data): %s %s\n", id, keep_data ? "keep" : "delete", ok ? "OK" : "FAILED",
                  ok ? "" : err);
    if (ok) {
        // remember that the user removed a built-in so first-boot logic leaves it alone
        if (builtinFind(id)) {
            uint32_t mask = nvsGetU32("bi_removed", 0);
            for (int i = 0; i < builtinCount(); ++i)
                if (strcmp(builtinAt(i)->id, id) == 0) mask |= 1u << i;
            nvsPutU32("bi_removed", mask);
        }
        busPost(Cmd::AppsChanged, id);
    }
    return ok;
}

int builtinCount() { return (int)(sizeof(kBuiltinPkgs) / sizeof(kBuiltinPkgs[0])) - 1; }
const BuiltinPkg *builtinAt(int i) {
    static BuiltinPkg p;
    if (i < 0 || i >= builtinCount()) return nullptr;
    p = {kBuiltinPkgs[i].id, kBuiltinPkgs[i].data, kBuiltinPkgs[i].len};
    return &p;
}
const BuiltinPkg *builtinFind(const char *id) {
    for (int i = 0; i < builtinCount(); ++i)
        if (strcmp(kBuiltinPkgs[i].id, id) == 0) return builtinAt(i);
    return nullptr;
}

bool builtinRemoved(int i) {
    return i >= 0 && i < builtinCount() && (nvsGetU32("bi_removed", 0) & (1u << i)) != 0;
}

bool restoreBuiltin(const char *id, InstallResult *res) {
    for (int i = 0; i < builtinCount(); ++i) {
        if (strcmp(kBuiltinPkgs[i].id, id) != 0) continue;
        if (!installBuffer(kBuiltinPkgs[i].data, kBuiltinPkgs[i].len, "builtin", res)) return false;
        const uint32_t mask = nvsGetU32("bi_removed", 0);
        if (mask & (1u << i)) nvsPutU32("bi_removed", mask & ~(1u << i));
        Serial.printf("[STORE] restored built-in %s\n", id);
        return true;
    }
    if (res) snprintf(res->msg, sizeof(res->msg), "%s is not a built-in app", id);
    return false;
}

void installBuiltinsOnFirstBoot() {
    const uint32_t removed = nvsGetU32("bi_removed", 0);
    for (int i = 0; i < builtinCount(); ++i) {
        if (removed & (1u << i)) continue;
        if (desk::repoInstalled(kFsRoot, kBuiltinPkgs[i].id)) continue;
        InstallResult r;
        installBuffer(kBuiltinPkgs[i].data, kBuiltinPkgs[i].len, "builtin", &r);
    }
}

}  // namespace sys
