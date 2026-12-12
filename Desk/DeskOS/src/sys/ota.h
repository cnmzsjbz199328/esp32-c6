// Local firmware update (phase H): stream a new app image into the inactive
// OTA slot, let IDF validate it (magic, chip, SHA-256), switch the boot slot.
// The new image boots in "pending verify" state and is confirmed only after
// the system has run healthily for 60 s (bootGuardHealthy point); a crash or
// reset before that makes the bootloader return to the previous slot.
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace sys {

struct OtaResult {
    bool ok = false;
    char msg[120] = {};
    char slot[8] = {};
    uint32_t bytes = 0;
    uint32_t ms = 0;
};

class OtaSession {
public:
    OtaSession() = default;
    ~OtaSession();
    bool begin(size_t total, OtaResult *res);  // false: res->msg says why
    bool write(const void *data, size_t n);
    bool finish();                             // validate + set boot slot
    void abort(const char *why);

private:
    uint32_t handle_ = 0;
    const void *part_ = nullptr;
    OtaResult *res_ = nullptr;
    size_t total_ = 0, got_ = 0;
    uint32_t t0_ = 0;
    bool open_ = false;
};

void otaBootReport();      // logs running slot, state, and a rollback that just happened
void otaConfirmIfPending(); // call at the health point
const char *otaRunningSlot();
const char *otaRunningState();  // "valid" | "pending" | "undefined" | ...
// A firmware upload is being written (any task). Stays true after a successful
// upload until the restart, so nothing else takes the radio meanwhile.
bool otaBusy();

}  // namespace sys
