#include "coop_link.h"

#include <Arduino.h>
#include <WiFi.h>
#include <esp_mac.h>
#include <esp_now.h>
#include <esp_random.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <string.h>

#include "../core/coop/coop_bot.h"
#include "net.h"
#include "settings.h"
#include "web.h"

// Informational Hello label only; the game/protocol configuration is unchanged.
#ifndef COOP_BOARD_TAG
#define COOP_BOARD_TAG "c6"
#endif

namespace sys {

namespace {
constexpr int kRxDepth = 16;          // radio/serial receive queue (packets)
constexpr int kLoopDepth = 16;        // practice loopback ring (packets)
constexpr uint32_t kSearchIdleMs = 180000;  // no session: give the radio back after 3 min without keys
constexpr uint32_t kSessionIdleMs = 300000; // in a session: leave after 5 min without keys

struct RxPkt {
    uint8_t mac[6];
    uint8_t len;
    uint8_t data[coop::kMaxPacket];
};

QueueHandle_t s_rx = nullptr;
volatile CoopMode s_mode = CoopMode::Off;
CoopLinkStats s_ls = {};
coop::Session s_player, s_partner;  // s_partner: practice bot only
coop::Bot s_bot, s_auto;
bool s_journey = false;
bool s_autoplay = false, s_covered = false, s_withdrawn = false;
uint16_t s_cover_epoch = 0;
coop::Mac s_self = {}, s_pal = {};
const coop::Mac kBotMac = {{0x02, 0x00, 0x00, 0x00, 0xB0, 0x7A}};  // locally administered
bool s_have_pal = false, s_auto_invite = false;
uint32_t s_last_user = 0;
char s_fw[14] = {};

// ---- ESP-NOW (Wi-Fi task): length check + copy into the queue, nothing else
void onRecv(const esp_now_recv_info_t *info, const uint8_t *data, int len) {
    if (!info || !data || len < (int)coop::kHeaderLen) {
        ++s_ls.rx_short;
        return;
    }
    if (len > (int)coop::kMaxPacket) {
        ++s_ls.rx_long;
        return;
    }
    RxPkt p;
    memcpy(p.mac, info->src_addr, 6);
    p.len = (uint8_t)len;
    memcpy(p.data, data, (size_t)len);
    if (xQueueSend(s_rx, &p, 0) == pdTRUE) ++s_ls.rx_queued;
    else ++s_ls.rx_full;
}

void onSent(const esp_now_send_info_t *, esp_now_send_status_t status) {
    if (status == ESP_NOW_SEND_SUCCESS) ++s_ls.tx_ok;
    else ++s_ls.tx_fail;
}

// ESP-NOW keeps at most 20 peers: remember the unicast ones we added and drop the
// oldest (never the current partner) before the table fills (review 44 L5).
constexpr int kPeerSlots = 8;
coop::Mac s_peers[kPeerSlots];
int s_npeers = 0;

void forgetOldestPeer() {
    for (int i = 0; i < s_npeers; ++i) {
        if (s_player.inSession() && s_peers[i] == s_player.partner()) continue;
        esp_now_del_peer(s_peers[i].b);
        for (int k = i; k + 1 < s_npeers; ++k) s_peers[k] = s_peers[k + 1];
        --s_npeers;
        return;
    }
}

struct RadioLink : coop::Transport {
    void send(const coop::Mac &dst, const uint8_t *d, size_t n) override {
        if (!esp_now_is_peer_exist(dst.b)) {
            if (!(dst == coop::kBroadcast) && s_npeers == kPeerSlots) forgetOldestPeer();
            esp_now_peer_info_t p = {};
            memcpy(p.peer_addr, dst.b, 6);
            p.channel = 0;  // the channel the STA interface is parked on
            p.ifidx = WIFI_IF_STA;
            p.encrypt = false;
            if (esp_now_add_peer(&p) != ESP_OK) {
                ++s_ls.tx_err;
                return;
            }
            ++s_ls.peers_added;
            if (!(dst == coop::kBroadcast) && s_npeers < kPeerSlots) s_peers[s_npeers++] = dst;
        }
        if (esp_now_send(dst.b, d, n) != ESP_OK) ++s_ls.tx_err;
    }
} s_radio_link;

// USB test link: the host tool (Desk/tools/coop_peer.py) reads these lines and
// answers with ":crx <mac> <hex>". Not a radio.
struct SerialLink : coop::Transport {
    void send(const coop::Mac &dst, const uint8_t *d, size_t n) override {
        char line[6 + 12 + 1 + 2 * coop::kMaxPacket + 2 + 1];  // tag, mac, space, hex, newline, NUL
        int k = snprintf(line, sizeof(line), "[CTX] %02x%02x%02x%02x%02x%02x ", dst.b[0], dst.b[1], dst.b[2],
                         dst.b[3], dst.b[4], dst.b[5]);
        static const char hex[] = "0123456789abcdef";
        for (size_t i = 0; i < n; ++i) line[k++] = hex[d[i] >> 4], line[k++] = hex[d[i] & 15];
        line[k++] = '\n';
        line[k] = 0;
        if (Serial.availableForWrite() < k) ++s_ls.tx_fail;  // the USB buffer would drop it
        Serial.write((const uint8_t *)line, (size_t)k);
        ++s_ls.tx_ok;
    }
} s_serial_link;

// Practice: the bot's session lives on this device; packets go through a ring
// and are delivered on the next coopLoop (never re-entrantly).
struct LoopPkt {
    uint8_t to;  // 0 player, 1 bot
    uint8_t len;
    uint8_t data[coop::kMaxPacket];
};
LoopPkt s_loop[kLoopDepth];
int s_loop_r = 0, s_loop_n = 0;
struct LoopLink : coop::Transport {
    uint8_t to = 0;
    void send(const coop::Mac &, const uint8_t *d, size_t n) override {
        if (s_loop_n == kLoopDepth || n > coop::kMaxPacket) {
            ++s_ls.tx_fail;
            return;
        }
        LoopPkt &p = s_loop[(s_loop_r + s_loop_n++) % kLoopDepth];
        p.to = to;
        p.len = (uint8_t)n;
        memcpy(p.data, d, n);
        ++s_ls.tx_ok;
    }
} s_to_bot, s_to_player;

void macStr(const coop::Mac &m, char out[18]) {
    snprintf(out, 18, "%02x:%02x:%02x:%02x:%02x:%02x", m.b[0], m.b[1], m.b[2], m.b[3], m.b[4], m.b[5]);
}

const char *noteName(coop::NoteKind k) {
    static const char *const n[] = {"pair_confirmed", "invite_in", "rejected", "no_answer", "partner_left",
                                    "link_lost", "link_back", "partner_offline", "run_start", "run_end",
                                    "level_clear", "sync_pause", "incompatible"};
    return (uint8_t)k < sizeof(n) / sizeof(n[0]) ? n[(uint8_t)k] : "?";
}

void radioDown() {
    s_npeers = 0;  // esp_now_deinit drops the whole table
    esp_now_unregister_recv_cb();
    esp_now_unregister_send_cb();
    esp_now_deinit();
    netReleaseRadio();
}
}  // namespace

const char *coopModeName(CoopMode m) {
    switch (m) {
        case CoopMode::Off: return "off";
        case CoopMode::Practice: return "practice";
        case CoopMode::Radio: return "radio";
        case CoopMode::UsbLink: return "serial";
    }
    return "?";
}

bool coopStart(CoopMode mode, char *err, size_t cap) {
    if (s_mode != CoopMode::Off) coopStop("restart");
    if (mode == CoopMode::Off) return true;
    const uint32_t now = millis();
    esp_read_mac(s_self.b, ESP_MAC_WIFI_STA);
    snprintf(s_fw, sizeof(s_fw), "%s-%s", COOP_BOARD_TAG, kFirmwareVersion);
    if (!s_rx) s_rx = xQueueCreate(kRxDepth, sizeof(RxPkt));
    if (!s_rx) {
        snprintf(err, cap, "out of memory");
        return false;
    }
    xQueueReset(s_rx);
    s_loop_r = s_loop_n = 0;
    s_have_pal = nvsGetBlob("coop_pal", s_pal.b, 6) && !s_pal.zero();
    coop::Transport *t = &s_serial_link;
    if (mode == CoopMode::Radio) {
        if (!netAcquireRadio(kCoopChannel, err, cap)) return false;
        esp_err_t e = esp_now_init();
        if (e == ESP_OK) e = esp_now_register_recv_cb(onRecv);
        if (e == ESP_OK) e = esp_now_register_send_cb(onSent);
        if (e == ESP_OK) {
            esp_now_peer_info_t p = {};
            memcpy(p.peer_addr, coop::kBroadcast.b, 6);
            p.ifidx = WIFI_IF_STA;
            e = esp_now_add_peer(&p);
        }
        if (e != ESP_OK) {
            snprintf(err, cap, "ESP-NOW start failed: %s", esp_err_to_name(e));
            radioDown();
            return false;
        }
        t = &s_radio_link;
    } else if (mode == CoopMode::Practice) {
        s_to_bot.to = 1;
        s_to_player.to = 0;
        t = &s_to_bot;
        s_partner.begin(kBotMac, esp_random(), "practice-bot", &s_to_player, now);
        coop::Bot::Skill sk;
        sk.jitter_ms = 60;
        sk.auto_lobby = false;  // the player chooses the level and starts
        sk.ready_delay_ms = 300;
        s_bot.begin(esp_random(), sk);
        s_partner.startDiscovery(now);
        s_auto_invite = true;
    }
    s_journey = false;
    s_player.begin(s_self, esp_random(), s_fw, t, now);
    // C6 key path: 25 ms debounce + 5 ms polling + up to one loop pass before ui::loop
    // hands the edge to the session (render ~3 ms, flush ~12 ms, LEDs ~3 ms, 5 ms yield):
    // about 55 ms worst case, 70 ms leaves margin (review 44 F3).
    s_player.setInputDelayMs(70);
    s_player.startDiscovery(now);
    s_mode = mode;
    s_last_user = now;
    ++s_ls.starts;
    char m[18];
    macStr(s_self, m);
    Serial.printf("[COOP] start mode=%s self=%s proto=%u.%u config=v%u/%08x fw=%s\n", coopModeName(mode), m,
                  coop::kProtoMajor, coop::kProtoMinor, coop::kConfigVersion, (unsigned)coop::configHash(), s_fw);
    return true;
}

void coopStop(const char *why) {
    if (s_mode == CoopMode::Off) return;
    const uint32_t now = millis();
    const CoopMode mode = s_mode;
    s_player.leave(coop::ByeReason::Exit, now);  // BYE to the partner, if any
    if (mode == CoopMode::Radio) {
        delay(15);  // let the three BYE frames leave before ESP-NOW stops
        radioDown();
    }
    s_mode = CoopMode::Off;
    ++s_ls.stops;
    coopStatus();
    const coop::Stats &st = s_player.stats();
    Serial.printf("[COOP] stop mode=%s why=\"%s\" tx=%u rx=%u retx=%u sync=%u link_lost=%u hash=%u/%u\n",
                  coopModeName(mode), why, (unsigned)st.tx, (unsigned)st.rx, (unsigned)st.retransmits,
                  (unsigned)st.sync_pauses, (unsigned)st.link_lost, (unsigned)st.hash_mismatch,
                  (unsigned)st.hash_checks);
    s_player.reset();
    s_partner.reset();
    s_auto_invite = false;
    s_journey = false;
    s_autoplay = false;
    s_covered = false;
    s_loop_r = s_loop_n = 0;
    if (s_rx) xQueueReset(s_rx);
}

CoopMode coopMode() { return s_mode; }
coop::Session &coopSession() { return s_player; }

void coopUserInput(uint32_t now) { s_last_user = now; }

void coopSetCovered(bool covered) {
    if (covered == s_covered) return;
    s_covered = covered;
    s_withdrawn = false;
    s_cover_epoch = 0xffff;
    Serial.printf("[COOP] screen %s\n", covered ? "covered by a system screen" : "visible again");
}

void coopInject(const uint8_t mac[6], const uint8_t *d, size_t n) {
    if (s_mode == CoopMode::Off || !s_rx) return;
    if (n < coop::kHeaderLen) {
        ++s_ls.rx_short;
        return;
    }
    if (n > coop::kMaxPacket) {
        ++s_ls.rx_long;
        return;
    }
    RxPkt p;
    memcpy(p.mac, mac, 6);
    p.len = (uint8_t)n;
    memcpy(p.data, d, n);
    if (xQueueSend(s_rx, &p, 0) == pdTRUE) ++s_ls.rx_queued;
    else ++s_ls.rx_full;
}

bool coopLoop(uint32_t now) {
    if (s_mode == CoopMode::Off) return false;
    const coop::Phase before = s_player.phase();
    const uint16_t epoch = s_player.epoch();
    const uint32_t waiting = uxQueueMessagesWaiting(s_rx);
    if (waiting > s_ls.rx_max_depth) s_ls.rx_max_depth = waiting;
    RxPkt p;
    for (int i = 0; i < kRxDepth && xQueueReceive(s_rx, &p, 0) == pdTRUE; ++i) {
        coop::Mac m;
        memcpy(m.b, p.mac, 6);
        s_player.onPacket(m, p.data, p.len, now);
    }
    if (s_mode == CoopMode::Practice) {
        for (int n = s_loop_n; n > 0 && s_loop_n; --n) {  // packets queued before this loop
            LoopPkt pk = s_loop[s_loop_r];
            s_loop_r = (s_loop_r + 1) % kLoopDepth;
            --s_loop_n;
            if (pk.to == 1) s_partner.onPacket(s_self, pk.data, pk.len, now);
            else s_player.onPacket(kBotMac, pk.data, pk.len, now);
        }
        if (s_auto_invite && s_player.phase() == coop::Phase::Discover) {
            for (int i = 0; i < s_player.peerCount(); ++i)
                if (s_player.peer(i).mac == kBotMac && s_player.invite(kBotMac, now)) s_auto_invite = false;
        }
        s_bot.tick(s_partner, now);
        s_partner.tick(now);
        coop::Note n;
        while (s_partner.popNote(&n)) {
        }
    }
    if (s_covered && s_player.inSession() && !s_player.linkLost()) {
        const coop::Phase p = s_player.phase();
        const bool mine = s_player.ready() & (1 << s_player.slot());
        if (!mine) s_withdrawn = false;
        if (p == coop::Phase::Lobby && mine && !s_withdrawn) {
            s_withdrawn = true;  // one request; the host's next STATE clears the bit (review 44 L3)
            s_player.lobbyReady(now);  // withdraw: nobody can see the game
        } else if (p >= coop::Phase::Preparing && p <= coop::Phase::RunEnd && s_cover_epoch != s_player.epoch()) {
            s_cover_epoch = s_player.epoch();
            s_player.localPause(coop::Why::Alert, now);
            Serial.printf("[COOP] covered by a system screen in %s: pause requested (alert)\n", coop::phaseName(p));
        }
    }
    if (s_autoplay && !s_covered) s_auto.tick(s_player, now);
    s_player.tick(now);
    coop::Note n;
    while (s_player.popNote(&n)) {
        Serial.printf("[COOP] note %s a=%ld b=%ld epoch=%u\n", noteName(n.kind), (long)n.a, (long)n.b,
                      s_player.epoch());
        if (n.kind == coop::NoteKind::PairConfirmed && s_mode == CoopMode::Radio) {
            const coop::Mac &pm = s_player.partner();
            if (!s_have_pal || s_pal != pm) {  // loop task: the NVS write never runs in the radio callback
                s_have_pal = nvsPutBlob("coop_pal", pm.b, 6);
                s_pal = pm;
            }
            char m[18];
            macStr(pm, m);
            Serial.printf("[COOP] partner %s remembered=%d host=%d\n", m, s_have_pal, s_player.isHost());
        }
        if (n.kind == coop::NoteKind::LevelClear) {
            // Only a real radio partner makes a two-player result; practice and the
            // USB test link are labelled as what they are.
            const char *rec = s_mode == CoopMode::Radio ? "duo" : s_mode == CoopMode::Practice ? "practice" : "serial-sim";
            static const char *const kLevel[coop::LEVEL_COUNT] = {"relay", "bridge", "split"};
            const char *lv = (unsigned)n.a < (unsigned)coop::LEVEL_COUNT ? kLevel[n.a] : "?";
            Serial.printf("[COOP] result level=%s time_ms=%ld record=%s\n", lv, (long)n.b, rec);
        }
    }
    const bool changed = s_player.phase() != before || s_player.epoch() != epoch;
    if (changed)
        Serial.printf("[COOP] phase %s -> %s epoch=%u host=%d\n", coop::phaseName(before),
                      coop::phaseName(s_player.phase()), s_player.epoch(), s_player.isHost());
    // Searching is not user activity: give the radio back when nobody plays.
    const uint32_t idle = now - s_last_user;
    if (idle > (s_player.inSession() ? kSessionIdleMs : kSearchIdleMs)) {
        coopStop(s_player.inSession() ? "no key for 5 min" : "no key for 3 min while searching");
        return true;
    }
    return changed;
}

bool coopKeepAwake() {
    return s_mode != CoopMode::Off && s_player.inSession() && !s_player.linkLost();
}

void coopAutoplay(bool on) {
    if (on && !s_autoplay) {
        coop::Bot::Skill sk;
        sk.jitter_ms = 60;
        s_auto.begin(esp_random(), sk);
    }
    s_autoplay = on && s_mode != CoopMode::Off;
    Serial.printf("[COOP] autoplay %s (test hook: presses are not physical keys)\n", s_autoplay ? "on" : "off");
}

bool coopAutoplaying() { return s_autoplay; }
void coopJourney(bool on) {
    s_journey = on;
    s_player.setJourney(on);
    s_partner.setJourney(on);
    Serial.printf("[COOP] journey %s\n", on ? "on" : "off");
}
bool coopJourneyEnabled() { return s_journey; }
bool coopForgetPal() {
    if (s_mode != CoopMode::Off) return false;
    const uint8_t empty[6] = {};
    if (!nvsPutBlob("coop_pal", empty, sizeof(empty))) return false;
    s_have_pal = false;
    s_pal = {};
    return true;
}

bool coopHoldsRadio() { return s_mode == CoopMode::Radio; }

const CoopLinkStats &coopLinkStats() { return s_ls; }

bool coopIsPal(const coop::Mac &m) { return s_have_pal && s_pal == m; }

void coopStatus() {
    const coop::Session &s = s_player;
    const coop::Stats &st = s.stats();
    const coop::RunDesc &r = s.run();
    Serial.printf("[COOP] status mode=%s phase=%s host=%d slot=%u epoch=%u session=%u link_lost=%d rtt=%u off=%ld level=%u seg=%u "
                  "attempt=%u charge=%d resolved=%u peers=%d\n",
                  coopModeName(s_mode), coop::phaseName(s.phase()), s.isHost(), s.slot(), s.epoch(), (unsigned)s.session(), s.linkLost(),
                  (unsigned)s.rtt(), (long)s.offset(), r.level, r.segment, r.attempt, s.charge(),
                  (unsigned)s.resolved(), s.peerCount());
    Serial.printf("[COOP] stats rx=%u tx=%u dec_short=%u dec_long=%u dec_magic=%u dec_version=%u dec_len=%u dec_type=%u "
                  "dec_payload=%u wrong_session=%u wrong_peer=%u stale_epoch=%u dup_rel=%u gap_rel=%u dup_action=%u "
                  "retx=%u rel_overflow=%u hash=%u/%u result_mismatch=%u sync=%u link_lost=%u late_events=%u "
                  "catchup=%u\n",
                  (unsigned)st.rx, (unsigned)st.tx, (unsigned)st.decode_err[1], (unsigned)st.decode_err[2],
                  (unsigned)st.decode_err[3], (unsigned)st.decode_err[4], (unsigned)st.decode_err[5],
                  (unsigned)st.decode_err[6], (unsigned)st.decode_err[7], (unsigned)st.wrong_session,
                  (unsigned)st.wrong_peer, (unsigned)st.stale_epoch, (unsigned)st.dup_rel, (unsigned)st.gap_rel,
                  (unsigned)st.dup_action, (unsigned)st.retransmits, (unsigned)st.rel_overflow,
                  (unsigned)st.hash_mismatch, (unsigned)st.hash_checks, (unsigned)st.result_mismatch,
                  (unsigned)st.sync_pauses, (unsigned)st.link_lost, (unsigned)st.late_events,
                  (unsigned)st.catchup_limit);
    Serial.printf("[COOP] link rx_queued=%u rx_short=%u rx_long=%u rx_full=%u rx_max_depth=%u tx_ok=%u tx_fail=%u "
                  "tx_err=%u peers=%u starts=%u stops=%u radio_lent=%d\n",
                  (unsigned)s_ls.rx_queued, (unsigned)s_ls.rx_short, (unsigned)s_ls.rx_long, (unsigned)s_ls.rx_full,
                  (unsigned)s_ls.rx_max_depth, (unsigned)s_ls.tx_ok, (unsigned)s_ls.tx_fail, (unsigned)s_ls.tx_err,
                  (unsigned)s_ls.peers_added, (unsigned)s_ls.starts, (unsigned)s_ls.stops, netRadioLent());
}

}  // namespace sys
