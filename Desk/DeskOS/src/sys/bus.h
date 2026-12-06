// Cross-task plumbing between the HTTP/net tasks and the loop task, which
// alone owns the display, the LED ring and the Lua VM.
//  - post(): fire-and-forget commands (launch app, apps changed, toast ...)
//  - requestStopApp(): synchronous "make sure app <id> is not running" used
//    by install/uninstall before they switch files
//  - status snapshot: written by the loop once per second, read by the web
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace sys {

enum class Cmd : uint8_t {
    AppsChanged,   // reload the app list
    Launch,        // arg = app id
    Key,           // arg[0] = 'a'|'b', arg[1] = 'c'lick | 'l'ong | 'd'own | 'u'p
    Toast,         // arg = text
    ShowPairCode,  // open the pairing overlay
    NetChanged,
    SettingsChanged,
    TimerCmd,      // arg = action string (see timer service)
    Reboot,
    FactoryReset,  // persist intent; erase on next boot before network/files open
};

struct Message {
    Cmd cmd;
    char arg[64];
};

void busBegin();
bool busPost(Cmd cmd, const char *arg = nullptr);
bool busPop(Message *m);

// Called by non-loop tasks; blocks up to timeout_ms. True when the app is not
// running (anymore).
bool busRequestStopApp(const char *id, uint32_t timeout_ms);
// Loop side: returns true and the id when a stop request is pending.
bool busPendingStop(char id_out[41]);
void busStopDone();

struct DeviceStatus {
    uint32_t uptime_s;
    uint32_t free_heap, max_alloc, min_free;
    uint64_t fs_total, fs_used;
    char app_id[41];          // foreground app or ""
    char app_state[12];       // running/paused/failed/idle
    uint16_t app_fps10;       // fps x10 over the last window
    uint32_t app_update_us, app_draw_us, app_flush_us, app_mem, app_mem_limit;
    char screen[16];
    uint8_t brightness;
    bool dimmed;
    char timer_json[200];     // filled by the timer service
};

void statusPut(const DeviceStatus &s);
DeviceStatus statusGet();

}  // namespace sys
