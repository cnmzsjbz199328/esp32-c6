#include "settings.h"

#include <Arduino.h>
#include <Preferences.h>
#include <esp_random.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <string.h>

namespace sys {

namespace {
const char *kNs = "desk";
SemaphoreHandle_t s_mu = nullptr;
Settings s_cur;

struct Lock {
    Lock() { xSemaphoreTakeRecursive(s_mu, portMAX_DELAY); }
    ~Lock() { xSemaphoreGiveRecursive(s_mu); }
};

template <typename T>
T clampv(T v, T lo, T hi) { return v < lo ? lo : (v > hi ? hi : v); }

void sanitize(Settings &s) {
    s.schema = 2;
    s.brightness = clampv<uint8_t>(s.brightness, 5, 100);
    s.dim_after_s = (s.dim_after_s == 0) ? 0 : clampv<uint16_t>(s.dim_after_s, 10, 3600);
    s.dim_level = clampv<uint8_t>(s.dim_level, 0, 100);
    s.focus_min = clampv<uint8_t>(s.focus_min, 1, 120);
    s.short_min = clampv<uint8_t>(s.short_min, 1, 60);
    s.long_min = clampv<uint8_t>(s.long_min, 1, 90);
    s.cycle_len = clampv<uint8_t>(s.cycle_len, 1, 12);
    s.countdown_s = clampv<uint16_t>(s.countdown_s, 5, 6000);
    s.tz[sizeof(s.tz) - 1] = s.tz_name[sizeof(s.tz_name) - 1] = 0;
    s.catalog_url[sizeof(s.catalog_url) - 1] = s.catalog_key[sizeof(s.catalog_key) - 1] = 0;
    if (!s.tz[0]) strcpy(s.tz, "UTC0");
}
}  // namespace

void settingsBegin() {
    if (!s_mu) s_mu = xSemaphoreCreateRecursiveMutex();
    Lock l;
    Preferences p;
    p.begin(kNs, true);
    Settings s;
    if (p.isKey("settings") && p.getBytesLength("settings") == sizeof(Settings)) {
        p.getBytes("settings", &s, sizeof(s));
        if (s.schema == 1) {
            // The old factory default was one minute dimming. Keep custom delays.
            if (s.dim_after_s == 60) s.dim_after_s = 600;
            s.schema = 2;
        } else if (s.schema != 2) s = Settings();
    }
    p.end();
    sanitize(s);
    s_cur = s;
}

Settings settingsGet() {
    Lock l;
    return s_cur;
}

bool settingsPut(const Settings &in) {
    Lock l;
    Settings s = in;
    sanitize(s);
    Preferences p;
    if (!p.begin(kNs, false)) return false;
    const bool ok = p.putBytes("settings", &s, sizeof(s)) == sizeof(s);
    p.end();
    if (ok) s_cur = s;
    return ok;
}

bool settingsFactoryReset() {
    Lock l;
    Preferences p;
    if (!p.begin(kNs, false)) return false;
    const bool ok = p.clear();
    p.end();
    if (ok) s_cur = Settings();
    return ok;
}

bool wifiCredsGet(char *ssid, size_t sc, char *pass, size_t pc) {
    Lock l;
    Preferences p;
    p.begin(kNs, true);
    const bool has = p.isKey("wssid");
    if (has) {
        p.getString("wssid", ssid, sc);
        p.getString("wpass", pass, pc);
    }
    p.end();
    return has && ssid[0];
}

bool wifiCredsPut(const char *ssid, const char *pass) {
    Lock l;
    Preferences p;
    if (!p.begin(kNs, false)) return false;
    const bool ok = p.putString("wssid", ssid) > 0 && (pass[0] == 0 || p.putString("wpass", pass) > 0);
    if (pass[0] == 0) p.remove("wpass");
    p.end();
    return ok;
}

void wifiCredsClear() {
    Lock l;
    Preferences p;
    if (p.begin(kNs, false)) {
        p.remove("wssid");
        p.remove("wpass");
        p.end();
    }
}

void apPassword(char *out, size_t cap) {
    Lock l;
    Preferences p;
    p.begin(kNs, false);
    if (!p.isKey("appass")) {
        char pw[9];
        for (int i = 0; i < 8; ++i) pw[i] = (char)('0' + esp_random() % 10);
        pw[8] = 0;
        p.putString("appass", pw);
    }
    p.getString("appass", out, cap);
    p.end();
}

bool nvsGetBlob(const char *key, void *out, size_t len) {
    Lock l;
    Preferences p;
    p.begin(kNs, true);
    const bool ok = p.isKey(key) && p.getBytesLength(key) == len && p.getBytes(key, out, len) == len;
    p.end();
    return ok;
}

bool nvsPutBlob(const char *key, const void *data, size_t len) {
    Lock l;
    Preferences p;
    if (!p.begin(kNs, false)) return false;
    const bool ok = p.putBytes(key, data, len) == len;
    p.end();
    return ok;
}

uint32_t nvsGetU32(const char *key, uint32_t def) {
    Lock l;
    Preferences p;
    p.begin(kNs, true);
    const uint32_t v = p.isKey(key) ? p.getUInt(key, def) : def;
    p.end();
    return v;
}

bool nvsPutU32(const char *key, uint32_t v) {
    Lock l;
    Preferences p;
    if (!p.begin(kNs, false)) return false;
    const bool ok = p.putUInt(key, v) == sizeof(v);
    p.end();
    return ok;
}

void nvsRemove(const char *key) {
    Lock l;
    Preferences p;
    if (p.begin(kNs, false)) {
        p.remove(key);
        p.end();
    }
}

}  // namespace sys
