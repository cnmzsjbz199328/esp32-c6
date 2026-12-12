// Device app-management service. The phone API, the on-device store and the
// online catalog all install/uninstall through here, so every source goes
// through the same receive -> verify -> stage -> switch pipeline.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "../core/repo.h"

namespace sys {

struct InstallResult {
    bool ok = false;
    desk::InstErr err = desk::InstErr::None;
    char msg[160] = {};
    char id[41] = {};
    char name[17] = {};
    char version[16] = {};
    char old_version[16] = {};
    bool replaced = false;
    uint32_t bytes = 0;
    uint32_t ms = 0;
};

struct InstallActivity {
    bool busy = false;
    uint32_t got = 0, total = 0, seq = 0;
    bool last_ok = false;
};
InstallActivity installActivity(); // short critical-section snapshot, never waits for installer
void appsvcBegin(void *loop_task_handle);

// Streaming install session; only one may be open at a time (any source).
class InstallSession {
public:
    InstallSession() = default;
    ~InstallSession();
    // source: "local" | "builtin" | "catalog"; expect_sha: verified catalog hash or null
    bool begin(const char *source, const uint8_t *expect_sha, InstallResult *res, uint32_t total = 0);
    bool write(const void *data, size_t n);
    bool finish();                 // fills the result given to begin()
    void abort(const char *why);   // connection dropped / cancelled
    uint32_t received() const;

private:
    desk::Installer *ins_ = nullptr;
    InstallResult *res_ = nullptr;
    uint32_t t0_ = 0;
    bool locked_ = false;
    void done(bool ok);
};

bool installBuffer(const uint8_t *data, size_t len, const char *source, InstallResult *res);
bool uninstallApp(const char *id, bool keep_data, char *err, size_t errlen);
bool installBusy();

// Built-in packages compiled into the firmware (default games).
struct BuiltinPkg {
    const char *id;
    const uint8_t *data;
    size_t len;
};
int builtinCount();
const BuiltinPkg *builtinAt(int i);
const BuiltinPkg *builtinFind(const char *id);
// First boot: install built-ins that were never installed (and not uninstalled by the user).
void installBuiltinsOnFirstBoot();
// True when the user uninstalled built-in i (it stays uninstalled across reboots).
bool builtinRemoved(int i);
// Reinstalls a built-in from the firmware copy and clears its "removed" mark.
bool restoreBuiltin(const char *id, InstallResult *res);

}  // namespace sys
