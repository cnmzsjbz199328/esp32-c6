// Wi-Fi connection manager. Station when configured; SoftAP "C6Desk-XXXX"
// (WPA2, password shown on screen) for provisioning or when the station
// fails, so a phone can always reach the device to fix the settings.
// netLoop() runs in the loop task; requests from the web task are queued.
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace sys {

enum class NetState : uint8_t { Off, ApOnly, Connecting, Connected, Failed };

struct NetStatus {
    NetState state;
    char ssid[33];
    char ip[16];
    int rssi;
    bool ap_on;
    char ap_ssid[20];
    char ap_pass[12];
    char ap_ip[16];
    int ap_clients;
    char last_error[64];
    uint32_t connects, disconnects;
    bool lent;  // the radio is lent to the co-op game (ESP-NOW, fixed channel)
};

void netBegin(bool safe_mode);
void netLoop(uint32_t now_ms);
void netSuspend(); // loop task only, retains credentials
void netResume();
NetStatus netStatus();
const char *netStateName(NetState s);
// From any task: try new credentials (saved only if the connection works).
void netRequestConnect(const char *ssid, const char *pass);
void netRequestAp();          // start provisioning AP
void netRequestForget();      // drop saved credentials, AP only
bool netOnline();             // station has an IP

// Exclusive radio for the co-op game (loop task only). Refused in safe mode and
// while an app install, catalog job or firmware upload is running. Stops the
// station (no reconnects), SoftAP and mDNS, keeps the saved credentials, and
// parks the STA interface on `channel`. netLoop() and light sleep leave the
// radio alone until netReleaseRadio() restores the previous policy
// (reconnect the saved network, or the setup AP).
bool netAcquireRadio(uint8_t channel, char *err, size_t cap);
void netReleaseRadio();
bool netRadioLent();

}  // namespace sys
