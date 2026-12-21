// Star Relay system service (loop task): owns the co-op Session(s), the link
// (ESP-NOW, USB-serial test link or the in-memory practice partner) and its
// lifecycle. The ESP-NOW receive callback only checks the length and copies the
// packet into a fixed-capacity queue; everything else runs in coopLoop().
// Radio ownership goes through sys::netAcquireRadio / netReleaseRadio.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "../core/coop/coop_session.h"

namespace sys {

enum class CoopMode : uint8_t { Off, Practice, Radio, UsbLink };  // UsbLink: USB test peer, not a radio
const char *coopModeName(CoopMode m);

constexpr uint8_t kCoopChannel = 6;  // legal in every regulatory domain (1-11)

struct CoopLinkStats {
    uint32_t rx_queued, rx_short, rx_long, rx_full, rx_max_depth;
    uint32_t tx_ok, tx_fail, tx_err, peers_added;
    uint32_t starts, stops;
};

bool coopStart(CoopMode mode, char *err, size_t cap);
void coopStop(const char *why);           // notifies the partner, frees the radio
CoopMode coopMode();
coop::Session &coopSession();             // the player's session
bool coopLoop(uint32_t now);              // true when the session state changed (redraw)
bool coopKeepAwake();                     // a run with a partner: counts as user activity
bool coopHoldsRadio();                    // blocks light sleep
void coopUserInput(uint32_t now);         // resets the idle release timers
// The co-op screen is covered by a system screen (timer alarm): runs pause
// (alert, once per epoch), lobby readiness is withdrawn, autoplay stops.
void coopSetCovered(bool covered);
// Inject a packet as if received (serial ":crx"); same queue and checks as the radio.
void coopInject(const uint8_t mac[6], const uint8_t *data, size_t len);
const CoopLinkStats &coopLinkStats();
bool coopIsPal(const coop::Mac &m);       // remembered partner (NVS "coop_pal")
void coopStatus();                        // one "[COOP] status ..." line
// Test hook (serial ":coop autoplay on"): a bot presses for the local player
// through the same Session calls as the keys. Logged; never physical-key evidence.
void coopAutoplay(bool on);
bool coopAutoplaying();
void coopJourney(bool on);  // product itinerary; diagnostic modes default off
bool coopJourneyEnabled();
bool coopForgetPal();

}  // namespace sys
