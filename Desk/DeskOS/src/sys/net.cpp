#include "net.h"

#include <Arduino.h>
#include <ESPmDNS.h>
#include <WiFi.h>
#include <esp_mac.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <string.h>

#include <esp_wifi.h>

#include "appsvc.h"
#include "bus.h"
#include "catalog.h"
#include "clock.h"
#include "ota.h"
#include "settings.h"

namespace sys {

namespace {
constexpr uint32_t kConnectTimeoutMs = 20000;
constexpr uint32_t kApLingerMs = 90000;      // keep the AP after provisioning succeeded
constexpr uint32_t kLostToFailMs = 60000;    // station lost this long -> AP for recovery
constexpr uint32_t kRetryMs = 300000;        // background retry while failed and no AP client

SemaphoreHandle_t s_mu = nullptr;
NetStatus s_st;
// pending request (from other tasks)
enum class Req : uint8_t { None, Connect, Ap, Forget } s_req = Req::None;
char s_req_ssid[33], s_req_pass[65];
// working state (loop task only)
char s_ssid[33], s_pass[65];
bool s_trying_new = false;  // credentials not yet saved
uint32_t s_conn_started = 0, s_connected_at = 0, s_lost_at = 0, s_failed_at = 0;
bool s_ap_for_provisioning = false;
volatile int s_disc_reason = 0;
bool s_mdns = false;
bool s_safe = false;
// co-op radio loan (loop task only)
bool s_lent = false, s_lent_ap = false, s_lent_prov = false;

struct Lock {
    Lock() { xSemaphoreTake(s_mu, portMAX_DELAY); }
    ~Lock() { xSemaphoreGive(s_mu); }
};

const char *reasonText(int r) {
    switch (r) {
        case 201: case 210: case 211: case 212: return "network not found";
        case 2: case 15: case 202: case 204: return "wrong password?";
        case 203: return "association failed";
        case 8: return "left network";
        case 0: return "timeout";
        default: return "disconnected";
    }
}

void setState(NetState st, const char *err = nullptr) {
    Lock l;
    s_st.state = st;
    if (err) snprintf(s_st.last_error, sizeof(s_st.last_error), "%s", err);
}

void startAp(bool provisioning) {
    if (s_st.ap_on) return;
    WiFi.mode(WIFI_AP_STA);
    char pass[12];
    apPassword(pass, sizeof(pass));
    WiFi.softAP(s_st.ap_ssid, pass);
    Lock l;
    s_st.ap_on = true;
    snprintf(s_st.ap_pass, sizeof(s_st.ap_pass), "%s", pass);
    snprintf(s_st.ap_ip, sizeof(s_st.ap_ip), "%s", WiFi.softAPIP().toString().c_str());
    s_ap_for_provisioning = provisioning;
    Serial.printf("[NET] AP %s up at %s\n", s_st.ap_ssid, s_st.ap_ip);
}

void stopAp() {
    if (!s_st.ap_on) return;
    WiFi.softAPdisconnect(true);
    WiFi.mode(WIFI_STA);
    Lock l;
    s_st.ap_on = false;
    s_st.ap_clients = 0;
    Serial.println("[NET] AP off");
}

void beginConnect(uint32_t now) {
    if (!s_st.ap_on) WiFi.mode(WIFI_STA);
    WiFi.disconnect(false, false);
    s_disc_reason = 0;
    WiFi.begin(s_ssid, s_pass[0] ? s_pass : nullptr);
    s_conn_started = now;
    {
        Lock l;
        snprintf(s_st.ssid, sizeof(s_st.ssid), "%s", s_ssid);
        s_st.ip[0] = 0;
    }
    setState(NetState::Connecting);
    Serial.printf("[NET] connecting to '%s'\n", s_ssid);  // never the password
}

void onConnected(uint32_t now) {
    s_connected_at = now;
    s_lost_at = 0;
    {
        Lock l;
        snprintf(s_st.ip, sizeof(s_st.ip), "%s", WiFi.localIP().toString().c_str());
        s_st.rssi = WiFi.RSSI();
        s_st.last_error[0] = 0;
        ++s_st.connects;
    }
    setState(NetState::Connected);
    if (s_trying_new) {
        wifiCredsPut(s_ssid, s_pass);
        s_trying_new = false;
    }
    if (!s_mdns) s_mdns = MDNS.begin("c6desk");
    if (s_mdns) MDNS.addService("http", "tcp", 80);
    clockStartSntp();
    Serial.printf("[NET] connected, ip %s rssi %d\n", s_st.ip, s_st.rssi);
    busPost(Cmd::NetChanged);
}

void onFailed(uint32_t now, const char *why) {
    s_failed_at = now;
    char msg[64];
    snprintf(msg, sizeof(msg), "%s: %s", s_ssid, why);
    setState(NetState::Failed, msg);
    Serial.printf("[NET] failed: %s (reason %d)\n", msg, (int)s_disc_reason);
    if (s_trying_new) {
        // keep the previously saved credentials
        char ss[33], pw[65];
        s_trying_new = false;
        if (wifiCredsGet(ss, sizeof(ss), pw, sizeof(pw))) {
            strcpy(s_ssid, ss);
            strcpy(s_pass, pw);
        }
    }
    if (!s_safe) startAp(true);
    busPost(Cmd::NetChanged);
}
}  // namespace

const char *netStateName(NetState s) {
    switch (s) {
        case NetState::Off: return "off";
        case NetState::ApOnly: return "ap";
        case NetState::Connecting: return "connecting";
        case NetState::Connected: return "connected";
        case NetState::Failed: return "failed";
    }
    return "?";
}

void netBegin(bool safe_mode) {
    s_mu = xSemaphoreCreateMutex();
    s_safe = safe_mode;
    memset(&s_st, 0, sizeof(s_st));
    uint8_t mac[6] = {};
    esp_read_mac(mac, ESP_MAC_WIFI_SOFTAP);  // valid before the Wi-Fi driver starts
    snprintf(s_st.ap_ssid, sizeof(s_st.ap_ssid), "C6Desk-%02X%02X", mac[4], mac[5]);
    WiFi.onEvent([](arduino_event_id_t ev, arduino_event_info_t info) {
        if (ev == ARDUINO_EVENT_WIFI_STA_DISCONNECTED) s_disc_reason = info.wifi_sta_disconnected.reason;
    });
    WiFi.persistent(false);
    WiFi.setAutoReconnect(true);
    WiFi.setHostname("c6desk");
    if (safe_mode) {
        WiFi.mode(WIFI_OFF);
        setState(NetState::Off, "safe mode");
        return;
    }
    WiFi.setSleep(false);
    if (wifiCredsGet(s_ssid, sizeof(s_ssid), s_pass, sizeof(s_pass))) {
        beginConnect(millis());
    } else {
        startAp(true);
        setState(NetState::ApOnly);
    }
}

void netLoop(uint32_t now) {
    if (s_safe || s_lent) return;  // requests wait until the co-op game returns the radio
    Req req;
    char rs[33], rp[65];
    {
        Lock l;
        req = s_req;
        s_req = Req::None;
        memcpy(rs, s_req_ssid, sizeof(rs));
        memcpy(rp, s_req_pass, sizeof(rp));
        memset(s_req_pass, 0, sizeof(s_req_pass));
        if (s_st.ap_on) s_st.ap_clients = WiFi.softAPgetStationNum();
    }
    if (req == Req::Connect) {
        memcpy(s_ssid, rs, sizeof(s_ssid));
        memcpy(s_pass, rp, sizeof(s_pass));
        s_trying_new = true;
        beginConnect(now);
    } else if (req == Req::Ap) {
        startAp(true);
        if (s_st.state != NetState::Connected && s_st.state != NetState::Connecting) setState(NetState::ApOnly);
    } else if (req == Req::Forget) {
        wifiCredsClear();
        WiFi.disconnect(false, true);
        s_ssid[0] = s_pass[0] = 0;
        startAp(true);
        setState(NetState::ApOnly, "Wi-Fi settings cleared");
        busPost(Cmd::NetChanged);
    }
    memset(rp, 0, sizeof(rp));

    const bool up = WiFi.status() == WL_CONNECTED;
    switch (s_st.state) {
        case NetState::Connecting:
            // Signed: beginConnect() may have stamped a millis() later than this loop's `now`
            // (e.g. the co-op screen returned the radio from the serial console this pass).
            if (up) onConnected(now);
            else if ((int32_t)(now - s_conn_started) > (int32_t)kConnectTimeoutMs) onFailed(now, reasonText(s_disc_reason));
            break;
        case NetState::Connected:
            if (!up) {
                if (!s_lost_at) {
                    s_lost_at = now;
                    Lock l;
                    ++s_st.disconnects;
                    Serial.printf("[NET] lost connection (reason %d)\n", (int)s_disc_reason);
                }
                if (now - s_lost_at > kLostToFailMs) onFailed(now, "connection lost");
            } else {
                if (s_lost_at) Serial.println("[NET] reconnected");
                s_lost_at = 0;
                Lock l;
                s_st.rssi = WiFi.RSSI();
                snprintf(s_st.ip, sizeof(s_st.ip), "%s", WiFi.localIP().toString().c_str());
            }
            if (s_st.ap_on && s_ap_for_provisioning && now - s_connected_at > kApLingerMs && s_st.ap_clients == 0)
                stopAp();
            break;
        case NetState::Failed:
            if (up) onConnected(now);
            else if (s_ssid[0] && now - s_failed_at > kRetryMs && s_st.ap_clients == 0) beginConnect(now);
            break;
        default:
            break;
    }
}

NetStatus netStatus() {
    Lock l;
    return s_st;
}

void netSuspend() {
    if (s_lent) {  // never reached: the co-op screen inhibits light sleep
        Serial.println("[NET] suspend refused: radio lent to co-op");
        return;
    }
    if (s_mdns) { MDNS.end(); s_mdns = false; }
    WiFi.mode(WIFI_OFF);
    { Lock l; s_st.ap_on = false; s_st.ap_clients = 0; s_st.ip[0] = 0; }
    setState(NetState::Off);
}
void netResume() {
    if (s_safe || s_lent) return;
    if (s_ssid[0]) beginConnect(millis());
    else { startAp(true); setState(NetState::ApOnly); }
}

bool netOnline() { return WiFi.status() == WL_CONNECTED; }

bool netAcquireRadio(uint8_t channel, char *err, size_t cap) {
    auto fail = [&](const char *m) {
        snprintf(err, cap, "%s", m);
        return false;
    };
    if (s_safe) return fail("safe mode: Wi-Fi is off");
    if (s_lent) return fail("radio already in use");
    // Never cut a write in progress; the user retries when it is done.
    if (installBusy() || otaBusy() || catalogView().busy) return fail("an install or update is running");
    s_lent_ap = s_st.ap_on;
    s_lent_prov = s_ap_for_provisioning;
    if (s_mdns) {
        MDNS.end();
        s_mdns = false;
    }
    WiFi.setAutoReconnect(false);
    stopAp();
    WiFi.disconnect(false, false);  // credentials stay in NVS and in RAM
    WiFi.mode(WIFI_STA);
    const esp_err_t e = esp_wifi_set_channel(channel, WIFI_SECOND_CHAN_NONE);
    wifi_country_t cc = {};
    esp_wifi_get_country(&cc);
    if (e != ESP_OK) {
        WiFi.setAutoReconnect(true);
        s_lent = true;  // let release() restore the previous policy
        netReleaseRadio();
        snprintf(err, cap, "channel %u refused: %s", channel, esp_err_to_name(e));
        return false;
    }
    s_lent = true;
    {
        Lock l;
        s_st.ip[0] = 0;
        s_st.lent = true;
    }
    setState(NetState::Off, "paused for co-op");
    Serial.printf("[NET] radio lent to co-op: channel %u, country %.2s (%u-%u), station/AP/mDNS paused\n", channel,
                  cc.cc, cc.schan, cc.schan + cc.nchan - 1);
    busPost(Cmd::NetChanged);
    return true;
}

void netReleaseRadio() {
    if (!s_lent) return;
    s_lent = false;
    {
        Lock l;
        s_st.lent = false;
    }
    WiFi.setAutoReconnect(true);
    if (s_ssid[0]) {
        beginConnect(millis());
        if (s_lent_ap) startAp(s_lent_prov);
    } else {
        startAp(true);
        setState(NetState::ApOnly);
    }
    Serial.printf("[NET] radio returned: %s\n", s_ssid[0] ? "reconnecting the saved network" : "setup AP");
    busPost(Cmd::NetChanged);
}

bool netRadioLent() { return s_lent; }

void netRequestConnect(const char *ssid, const char *pass) {
    Lock l;
    snprintf(s_req_ssid, sizeof(s_req_ssid), "%s", ssid);
    snprintf(s_req_pass, sizeof(s_req_pass), "%s", pass ? pass : "");
    s_req = Req::Connect;
}

void netRequestAp() {
    Lock l;
    s_req = Req::Ap;
}

void netRequestForget() {
    Lock l;
    s_req = Req::Forget;
}

}  // namespace sys
