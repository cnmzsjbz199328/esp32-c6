// Persistent settings in NVS (namespace "desk", versioned by `schema`).
// All functions are thread-safe; get() returns a copy.
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace sys {

struct Settings {
    uint8_t schema = 2;
    uint8_t brightness = 80;     // % (5..100)
    uint16_t dim_after_s = 600;   // 0 = never
    uint8_t dim_level = 15;      // legacy field, screen-off always uses 0%
    uint8_t led_max = 80;        // per-channel cap 0..255
    char tz[64] = "UTC0";        // POSIX TZ string (DST rules included)
    char tz_name[40] = "UTC";    // label shown to people
    bool clock_24h = true;
    // timer
    uint8_t focus_min = 25, short_min = 5, long_min = 15, cycle_len = 4;
    uint16_t countdown_s = 300;
    bool auto_next = true;       // pomodoro: start the next phase automatically
    // online catalog
    char catalog_url[128] = "";
    char catalog_key[132] = "";  // hex uncompressed P-256 public key (130 chars)
};

void settingsBegin();
Settings settingsGet();
bool settingsPut(const Settings &s);  // validates ranges, saves, returns false on NVS error
bool settingsFactoryReset();          // erases the whole "desk" namespace (Wi-Fi, tokens, settings)

// Wi-Fi credentials (never logged)
bool wifiCredsGet(char *ssid, size_t ssid_cap, char *pass, size_t pass_cap);
bool wifiCredsPut(const char *ssid, const char *pass);
void wifiCredsClear();
// SoftAP password, generated once (8 digits) and shown on the device screen.
void apPassword(char *out, size_t cap);

// Small generic NVS helpers for other services (timer checkpoints, catalog seq...).
bool nvsGetBlob(const char *key, void *out, size_t len);
bool nvsPutBlob(const char *key, const void *data, size_t len);
uint32_t nvsGetU32(const char *key, uint32_t def);
bool nvsPutU32(const char *key, uint32_t v);
void nvsRemove(const char *key);

}  // namespace sys
