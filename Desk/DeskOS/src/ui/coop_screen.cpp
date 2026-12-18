// Star Relay (CO-OP) native screen: menu, Wi-Fi notice, partner search,
// invitation, lobby and the levels (RELAY, BRIDGE, chapter 1 SPLIT). Game rules and sync live in
// core/coop (shared with the S3); the link lives in sys/coop_link.
// Keys (rawKeys): A down = action / confirm, B click = next / pause / ready,
// B held 1 s = leave (the partner is told). Text is English, size 1.
#include <Arduino.h>
#include <string.h>

#include "../core/coop/coop_session.h"
#include "../hal/buttons.h"
#include "../hal/display.h"
#include "../hal/leds.h"
#include "../sys/coop_link.h"
#include "screens.h"
#include "coop_art.h"

namespace ui {

namespace {
using namespace coop;

constexpr uint16_t kGreen = 0x4F2B, kDim = 0x4208, kGround = 0x6B4D, kPlank = 0xC48A;

enum class Page : uint8_t { Menu, Notice, How, Session };

const char *rejectText(Reject r) {
    switch (r) {
        case Reject::Declined: return "DECLINED";
        case Reject::Busy: return "PARTNER BUSY";
        case Reject::Version: return "VERSION MISMATCH";
        case Reject::Config: return "CONFIG MISMATCH";
        case Reject::Game: return "OTHER GAME";
        case Reject::Caps: return "LEVELS MISSING";
        default: return "NO ANSWER";
    }
}

class CoopScreen : public Screen {
public:
    explicit CoopScreen(int start) {
        journey_ = start == 0 || start == 4;
        if (journey_) begin(start == 4 ? sys::CoopMode::Practice : sys::CoopMode::Radio);
        else if (start == 1) begin(sys::CoopMode::Practice);
        else if (start == 2) begin(sys::CoopMode::Radio);
        else if (start == 3) begin(sys::CoopMode::UsbLink);
    }
    ~CoopScreen() override { sys::coopStop("screen closed"); }
    const char *name() const override { return "coop"; }
    bool rawKeys() const override { return true; }
    uint32_t refreshMs() const override { return gamePhase() ? 31 : 100; }
    int ledSlot() const override { return page_ == Page::Menu ? sel_ * 3 % 8 : -1; }
    bool ledFx(desk::FxSpec *out, uint32_t now) const override {
        if (page_ != Page::Session || sys::coopMode() == sys::CoopMode::Off) return false;
        const Session &s = sys::coopSession();
        const Phase p = s.phase();
        if (s.linkLost() || p == Phase::Paused) {
            *out = {desk::Fx::Breathe, desk::kLedAccent, desk::kLvlDim, 0, 0, 2000, 0, now};
            return true;
        }
        if (p == Phase::Discover || p == Phase::Inviting) {
            *out = {desk::Fx::Busy, desk::kLedSelect, desk::kLvlDim, 0, 0, 1000, 0, now};
            return true;
        }
        if (!gamePhase()) return false;
        uint32_t frac = 0;
        if (s.run().level == LEVEL_SPLIT) {
            // My ring shows the partner's colour while the partner holds for me, else my progress.
            static constexpr desk::Rgb kHeroLed[2] = {{0, 150, 255}, {255, 110, 0}};
            const SplitState &st = s.split().cur();
            const int me = s.slot() & 1;
            if (p == Phase::Playing && st.r[me].lit) {
                *out = {desk::Fx::Progress, kHeroLed[me ^ 1], desk::kLvlFocus, 0, 32768, 0, 0, 0};
                return true;
            }
            const int32_t len = config().split.sec[s.run().segment % kSegments].length * 100, x = st.r[me].x;
            frac = x <= 0 ? 0 : x >= len ? 32768 : (uint32_t)((int64_t)x * 32768 / len);
            *out = {desk::Fx::Progress, kHeroLed[me], desk::kLvlDim, 0, (uint16_t)frac, 0, 0, 0};
            return true;
        }
        if (s.run().level == LEVEL_RELAY) {
            frac = (uint32_t)(s.charge() < 0 ? 0 : s.charge()) * 32768 / config().relay.cells;
        } else {
            const int32_t len = config().bridge.seg[s.run().segment].length * 100;
            const int32_t x = s.bridge().cur().x;
            frac = x <= 0 ? 0 : x >= len ? 32768 : (uint32_t)((int64_t)x * 32768 / len);
        }
        *out = {desk::Fx::Progress, s.run().level == LEVEL_RELAY ? desk::kLedAccent : desk::kLedSelect,
                desk::kLvlFocus, 0, (uint16_t)(frac > 32768 ? 32768 : frac), 0, 0, 0};
        return true;
    }

    void enter() override {
        if (covered_) sys::coopSetCovered(false);
        covered_ = false;
    }
    void leave() override {
        // push() calls leave() while this screen is still on top (something covers it,
        // e.g. the timer alarm); pop()/home() call it after removing it (closing).
        if (closing_ || top() != this || sys::coopMode() == sys::CoopMode::Off) return;
        covered_ = true;
        sys::coopSetCovered(true);  // the service pauses any run and withdraws lobby readiness
    }

    void event(const Event &e) override {
        const uint32_t now = millis();
        sys::coopUserInput(now);
        if (e.key == Key::B && e.ev == Ev::Long) {
            closing_ = true;
            sys::coopStop("B hold: leave");
            pop();
            return;
        }
        const bool a = e.key == Key::A && e.ev == Ev::Down;
        const bool b = e.key == Key::B && e.ev == Ev::Click;
        if (e.key == Key::A && e.ev == Ev::Up) {
            if (page_ == Page::Session) sys::coopSession().actionUp(e.t, now);
            return;
        }
        if (!a && !b) return;
        switch (page_) {
            case Page::Menu:
                if(journey_){if(a)begin(sys::CoopMode::Radio);return;}
                if (b) sel_ = (sel_ + 1) % 3;
                else if (sel_ == 0) page_ = Page::Notice;
                else if (sel_ == 1) begin(sys::CoopMode::Practice);
                else page_ = Page::How;
                return;
            case Page::Notice:
                if (a) begin(sys::CoopMode::Radio);
                else page_ = Page::Menu;
                return;
            case Page::How: page_ = Page::Menu; return;
            case Page::Session: sessionKey(a, e.t, now); return;
        }
    }

    void tick(uint32_t now) override {
        if (page_ != Page::Session) return;
        if (sys::coopMode() == sys::CoopMode::Off) {  // stopped by the idle rule
            if(journey_){closing_=true;pop();return;}
            page_ = Page::Menu;
            toast("CO-OP CLOSED");
            return;
        }
        Session &s = sys::coopSession();
        const Phase p = s.phase();
        if (journey_ && !covered_) {
            if (p == Phase::Discover) {
                for (int i=0;i<s.peerCount();++i) {
                    const Peer &peer=s.peer(i);
                    if (peer.why==Reject::None && sys::coopIsPal(peer.mac) && macCmp(s.self(),peer.mac)<0 &&
                        !reconnect_attempted_) {
                        reconnect_attempted_=true;
                        s.invite(peer.mac,now);
                        break;
                    }
                }
            } else if (p==Phase::Invited && sys::coopIsPal(s.inviter()) && !reconnect_attempted_) {
                reconnect_attempted_=true;
                s.answerInvite(true,now);
            }
            if (p==Phase::Lobby && s.clockOk() && !s.linkLost() && auto_ready_session_!=s.session() &&
                s.hostState().clears==0) {
                auto_ready_session_=s.session();
                if (!(s.ready() & (1<<s.slot()))) s.lobbyReady(now);
            }
        }
        // SPLIT: the run only sees key edges, so a key already held when a run starts is entered
        // once at its start (debounced physical state; injected test keys are not affected).
        if ((p == Phase::Countdown || p == Phase::Playing) && s.run().level == LEVEL_SPLIT && s.run().committed &&
            hold_epoch_ != s.run().epoch && !covered_) {
            hold_epoch_ = s.run().epoch;
            if (hal::buttonRawHeld(hal::KEY_A) && !s.holding()) s.actionDown(now, now);
        }
        if (p != last_phase_) phase_since_ = now;
        if (last_phase_ == Phase::Inviting && p == Phase::Discover) toast(rejectText(s.rejectWhy()));
        if (p == Phase::Ended && last_phase_ != Phase::Ended && s.endWhy() == End::PartnerLeft) toast("PARTNER LEFT");
        if (p==Phase::RunEnd && last_phase_!=p && s.lastOutcome()==Outcome::LevelClear)
            transition_at_=now;
        else if (p==Phase::LevelClear && !transition_at_) transition_at_=now;
        else if (p==Phase::Preparing) transition_at_=0;
        last_phase_ = p;
        const Session::Feedback &fb = s.feedback();
        if (fb.at != last_fb_) {  // LEDs add to the screen, never replace it
            last_fb_ = fb.at;
            if (s.run().level == LEVEL_RELAY && fb.ball != 0xffff) {
                const bool miss = fb.result == RES_MISS;
                hal::ledFlash(hal::LED_FEEDBACK, {desk::Fx::Flash, miss ? desk::kLedBad : desk::kLedOk,
                                                  fb.result == RES_PERFECT ? desk::kLvlMax : desk::kLvlFocus, 0, 0, 0, 1,
                                                  now});
            }
        }
    }

    void render(Arduino_GFX *g, uint32_t now) override {
        const uint32_t t0 = micros();
        g->fillScreen(col::BG);
        switch (page_) {
            case Page::Menu: drawMenu(g); break;
            case Page::Notice: drawNotice(g); break;
            case Page::How: drawHow(g); break;
            case Page::Session: drawSession(g, now); break;
        }
        perf(now, micros() - t0);
    }

private:
    void begin(sys::CoopMode mode) {
        char err[80];
        if (!sys::coopStart(mode, err, sizeof(err))) {
            Serial.printf("[COOP] start refused: %s\n", err);
            page_ = Page::Menu;
            toast(err);
            return;
        }
        sys::coopJourney(journey_);
        mode_ = mode;
        page_ = Page::Session;
        peer_sel_ = row_ = 0;
        last_phase_ = Phase::Discover;
    }

    bool gamePhase() const {
        if (page_ != Page::Session || sys::coopMode() == sys::CoopMode::Off) return false;
        const Phase p = sys::coopSession().phase();
        return p >= Phase::Preparing && p <= Phase::LevelClear;
    }

    void sessionKey(bool a, uint32_t edge, uint32_t now) {
        Session &s = sys::coopSession();
        switch (s.phase()) {
            case Phase::Idle:
            case Phase::Discover:
                if (!a) {
                    peer_sel_ = s.peerCount() ? (peer_sel_ + 1) % s.peerCount() : 0;
                } else if (s.peerCount()) {
                    const Peer &p = s.peer(peer_sel_ % s.peerCount());
                    if (p.why != Reject::None) toast(rejectText(p.why));
                    else s.invite(p.mac, now);
                } else if (!s.discovering(now)) {
                    s.startDiscovery(now);
                }
                return;
            case Phase::Inviting:
                if (!a) s.cancelInvite(now);  // tells the invited board (review 44 F1)
                return;
            case Phase::Invited: s.answerInvite(a, now); return;
            case Phase::Lobby:
                if (journey_) {
                    if (a && !(s.ready() & (1<<s.slot()))) s.lobbyReady(now);
                    else if (!a && journeyDone(s)) {
                        closing_=true; sys::coopStop("journey complete"); pop();
                    }
                    return;
                }
                if (!a) row_ = (row_ + 1) % 3;
                else if (row_ == 0) s.lobbyLevel(now);
                else if (row_ == 1) s.lobbySwap(now);
                else s.lobbyReady(now);
                return;
            case Phase::Ended:
                s.reset();
                s.startDiscovery(now);
                return;
            default: break;
        }
        if (a) {
            pending_edge_ = edge;
            have_pending_ = true;
            s.actionDown(edge, now);
        } else {
            s.pauseKey(now);
        }
    }

    // ---- perf: one line per 1 s window while a game page is shown
    void perf(uint32_t now, uint32_t render_us) {
        if (!gamePhase()) {
            win_frames_ = 0;
            win_start_ = now;
            return;
        }
        if (have_frame_) {
            const uint32_t fl = hal::lastFlushUs();
            if (fl > win_flush_max_) win_flush_max_ = fl;
            if (frame_edge_valid_) {  // previous frame showed the press; its flush has ended now
                const uint32_t lat = prev_end_ + fl / 1000 - frame_edge_;
                if (lat > win_lat_max_) win_lat_max_ = lat;
                frame_edge_valid_ = false;
            }
        }
        if (have_pending_) frame_edge_ = pending_edge_, frame_edge_valid_ = true, have_pending_ = false;
        have_frame_ = true;
        prev_end_ = millis();
        if (!win_frames_) win_start_ = now;
        ++win_frames_;
        if (render_us > win_render_max_) win_render_max_ = render_us;
        const Session &s = sys::coopSession();
        if (s.phase() != Phase::Playing || s.linkLost() || s.frozen()) win_paused_ = true;
        if (now - win_start_ >= 1000) {
            Serial.printf("[CPF] seq=%u ms=%u frames=%u render_max_us=%u flush_max_us=%u key_lat_max_ms=%u "
                          "level=%u phase=%s paused=%d mode=%s\n",
                          (unsigned)perf_seq_++, (unsigned)(now - win_start_), (unsigned)win_frames_,
                          (unsigned)win_render_max_, (unsigned)win_flush_max_, (unsigned)win_lat_max_,
                          s.run().level, phaseName(s.phase()), win_paused_, sys::coopModeName(sys::coopMode()));
            win_frames_ = 0;
            win_render_max_ = win_flush_max_ = win_lat_max_ = 0;
            win_paused_ = false;
        }
    }

    // ---- drawing
    void badge(Arduino_GFX *g) const {
        const sys::CoopMode m = sys::coopMode();
        if (m == sys::CoopMode::Practice) {
            g->fillRect(74, 0, 54, 11, col::ACCENT);
            text(g, "PRACTICE", 77, 2, col::BG);
        } else if (m == sys::CoopMode::UsbLink) {
            g->fillRect(98, 0, 30, 11, col::BLUE);
            text(g, "SIM", 104, 2, col::TEXT);
        } else if (m == sys::CoopMode::Radio) {
            text(g, "DUO", 108, 2, col::OK);
        }
    }

    void topBar(Arduino_GFX *g, const char *title) const {
        g->fillRect(0, 0, 128, 11, col::CARD);
        text(g, title, 2, 2, col::ACCENT);
        badge(g);
    }

    void drawMenu(Arduino_GFX *g) const {
        if(journey_){topBar(g,"STAR RELAY");textCenter(g,"LINK NOT READY",48,col::MUTED);drawFooter(g,"A RETRY  HOLD B BACK");return;}
        topBar(g, "CO-OP");
        textCenter(g, "STAR RELAY", 18, col::ACCENT, 1);
        textCenter(g, "two players, one key", 30, col::MUTED);
        static const char *const rows[3] = {"FIND PARTNER", "PRACTICE (BOT)", "HOW TO PLAY"};
        for (int i = 0; i < 3; ++i) {
            const int y = 46 + i * 20;
            const bool on = i == sel_;
            g->fillRoundRect(4, y, 120, 17, 4, on ? col::LINE : col::BG);
            if (on) g->drawRoundRect(4, y, 120, 17, 4, col::ACCENT);
            text(g, rows[i], 10, y + 5, on ? col::TEXT : col::MUTED);
        }
        drawFooter(g, "A OPEN  B NEXT");
    }

    void drawNotice(Arduino_GFX *g) const {
        topBar(g, "FIND PARTNER");
        textWrap(g, "Co-op talks to the other board directly. Wi-Fi and the phone page pause until you leave.", 4, 18,
                 20, 7, col::TEXT);
        drawFooter(g, "A CONTINUE  B BACK");
    }

    void drawHow(Arduino_GFX *g) const {
        topBar(g, "HOW TO PLAY");
        textWrap(g, "RELAY: press A when the ball reaches your ring (green). 8 cells open the door.", 3, 15, 20, 5,
                 col::TEXT);
        textWrap(g, "BRIDGE: runner A jumps, builder A opens a bridge. Swap after a section.", 3, 68, 20, 4, col::TEXT);
        drawFooter(g, "B PAUSE  HOLD B LEAVE");
    }

    void drawSession(Arduino_GFX *g, uint32_t now) {
        const Session &s = sys::coopSession();
        const Phase p = s.phase();
        if (p <= Phase::Invited || p == Phase::Ended) return drawSearch(g, s, now);
        if (p == Phase::Lobby) return drawLobby(g, s, now);
        if (s.run().level == LEVEL_RELAY) drawRelay(g, s, now);
        else if (s.run().level == LEVEL_SPLIT) drawSplit(g, s, now);
        else drawBridge(g, s, now);
        drawOverlay(g, s, now);
    }

    void drawSearch(Arduino_GFX *g, const Session &s, uint32_t now) {
        topBar(g, sys::coopMode() == sys::CoopMode::Practice ? "PRACTICE" : "FIND PARTNER");
        char me[5], line[32];
        macCode(s.self(), me);
        if(journey_) snprintf(line,sizeof(line),"YOU %s  LOCAL LINK",me);
        else snprintf(line, sizeof(line), "YOU %s  CH %u", me, sys::kCoopChannel);
        text(g, line, 3, 15, col::MUTED);
        const Phase p = s.phase();
        if (p == Phase::Invited) {
            char who[5];
            macCode(s.inviter(), who);
            g->fillRoundRect(6, 36, 116, 52, 6, col::CARD);
            g->drawRoundRect(6, 36, 116, 52, 6, col::ACCENT);
            textCenter(g, "INVITE FROM", 44, col::MUTED);
            snprintf(line, sizeof(line), "%s%s", who, sys::coopIsPal(s.inviter()) ? " *" : "");
            textCenter(g, line, 57, col::ACCENT, 2);
            drawFooter(g, "A JOIN  B NO");
            return;
        }
        if (p == Phase::Ended) {
            textCenter(g, s.endWhy() == End::PartnerLeft ? "PARTNER LEFT" : "SESSION ENDED", 52, col::BAD);
            drawFooter(g, "A SEARCH AGAIN");
            return;
        }
        if (p == Phase::Inviting) {
            textCenter(g, "INVITING...", 52, col::ACCENT);
            drawFooter(g, "B CANCEL");
            return;
        }
        const int n = s.peerCount();
        if (!n) {
            if (s.discovering(now)) {
                snprintf(line, sizeof(line), "SEARCHING%.*s", (int)(now / 400 % 4), "...");
                text(g, line, 34, 54, col::TEXT);
                textCenter(g, "open CO-OP on the", 76, col::MUTED);
                textCenter(g, "other board too", 86, col::MUTED);
            } else {
                textCenter(g, "WAITING FOR PAL", 54, col::MUTED);
            }
            drawFooter(g, s.discovering(now) ? "HOLD B LEAVE" : "A SEARCH AGAIN");
            return;
        }
        for (int i = 0; i < n && i < 4; ++i) {
            const Peer &pe = s.peer(i);
            const int y = 30 + i * 20;
            const bool on = i == peer_sel_ % n;
            g->fillRoundRect(3, y, 122, 17, 4, on ? col::LINE : col::BG);
            if (on) g->drawRoundRect(3, y, 122, 17, 4, col::ACCENT);
            char code[5];
            macCode(pe.mac, code);
            snprintf(line, sizeof(line), "%s %s%s", strncmp(pe.hello.fw, "c6-", 3) == 0 ? "C6" :
                     strncmp(pe.hello.fw, "s3-", 3) == 0 ? "S3" : "?",
                     code, sys::coopIsPal(pe.mac) ? " *" : "");
            text(g, line, 8, y + 5, pe.why == Reject::None ? col::TEXT : col::MUTED);
            if (pe.why != Reject::None) text(g, "!", 116, y + 5, col::BAD);
        }
        drawFooter(g, "A INVITE  B NEXT");
    }

    void drawLobby(Arduino_GFX *g, const Session &s, uint32_t now) {
        if (journey_) {
            relayart::stars(g);
            const bool complete=journeyDone(s);
            if(complete) {
                drawChapterScene(g,s,now,complete);
                return;
            }
            textCenter(g,"CONNECTED",12,relayart::white);
            relayart::astronaut(g,38,69,relayart::Hero::Nova);
            relayart::astronaut(g,90,69,relayart::Hero::Echo);
            text(g,"NOVA",26,71,relayart::cyan);
            text(g,"ECHO",78,71,relayart::amber);
            textCenter(g,"CHAPTER 1",79,col::ACCENT);
            const bool mine=s.ready()&(1<<s.slot()), pal=s.ready()&(1<<(s.slot()^1));
            if(s.linkLost()) {
                textCenter(g,"PARTNER OFFLINE",96,col::BAD);
                drawFooter(g,"HOLD B TO LEAVE");
                return;
            }
            textCenter(g,!s.clockOk()?"SYNCING CLOCK...":mine?(pal?"STARTING...":"WAITING FOR PAL"):"GET READY",96,col::TEXT);
            drawFooter(g,"PAIRING COMPLETE");
            return;
        }
        topBar(g, "LOBBY");
        const StateMsg &h = s.hostState();
        char line[32], code[5];
        macCode(s.partner(), code);
        if (sys::coopMode() == sys::CoopMode::Practice) snprintf(line, sizeof(line), "WITH PRACTICE BOT");
        else snprintf(line, sizeof(line), "WITH %s%s", code, sys::coopIsPal(s.partner()) ? " *" : "");
        text(g, line, 3, 15, col::MUTED);
        if (s.linkLost()) text(g, "PARTNER OFFLINE", 3, 25, col::BAD);
        else if (!s.clockOk()) text(g, "SYNCING CLOCK...", 3, 25, col::MUTED);
        const uint8_t lv = h.level % LEVEL_COUNT;
        const uint8_t me = (uint8_t)(1 << s.slot()), pal = (uint8_t)(1 << (s.slot() ^ 1));
        char r0[24], r1[24], r2[24];
        static const char *const kLevelName[LEVEL_COUNT] = {"RELAY", "BRIDGE", "SPLIT"};
        snprintf(r0, sizeof(r0), "LEVEL %s%s", kLevelName[lv], (h.cleared >> lv) & 1 ? " +" : "");
        snprintf(r1, sizeof(r1), "START %s", (h.swap & 1) == s.slot() ? "YOU" : "PAL");
        snprintf(r2, sizeof(r2), "READY %s/%s", h.ready & me ? "YOU" : "-", h.ready & pal ? "PAL" : "-");
        const char *rows[3] = {r0, r1, r2};
        for (int i = 0; i < 3; ++i) {
            const int y = 38 + i * 21;
            const bool on = i == row_;
            g->fillRoundRect(3, y, 122, 18, 4, on ? col::LINE : col::BG);
            if (on) g->drawRoundRect(3, y, 122, 18, 4, col::ACCENT);
            text(g, rows[i], 8, y + 5, on ? col::TEXT : col::MUTED);
        }
        if (lv < 2 && h.progress[lv]) {  // SPLIT's checkpoint stays on the host
            snprintf(line, sizeof(line), "checkpoint %u/3", h.progress[lv] + 1);
            text(g, line, 64, 28, col::ACCENT);
        }
        (void)now;
        drawFooter(g, "A SET  B NEXT");
    }

    // v4 journey: chapter 1 (SPLIT) is the whole itinerary.
    static bool journeyDone(const Session &s) { return (s.hostState().cleared >> LEVEL_SPLIT) & 1; }

    void drawChapterScene(Arduino_GFX *g,const Session &s,uint32_t now,bool complete) {
        if (s.run().level == LEVEL_SPLIT) return drawSplitEnd(g, s);
        relayart::chapterScene(g,transition_at_?now-transition_at_:1600,complete);
        textCenter(g,complete?"TOGETHER!":"POWER RESTORED",8,relayart::white);
        textCenter(g,complete?"NOVA + ECHO":"TO THE BRIDGE",23,relayart::mint);
        char who[24];
        snprintf(who,sizeof(who),"YOU: %s",relayart::heroName(relayart::heroForSlot(s.slot())));
        textCenter(g,who,39,relayart::heroColor(relayart::heroForSlot(s.slot())));
        const bool lobby=s.phase()==Phase::Lobby;
        if(s.linkLost()) {
            textCenter(g,"PARTNER OFFLINE",53,col::BAD);
            drawFooter(g,"HOLD B TO LEAVE");
            return;
        }
        const bool mine=s.ready()&(1<<s.slot()), pal=s.ready()&(1<<(s.slot()^1));
        drawFooter(g,lobby?(mine?(pal?"STARTING...":"WAIT FOR PARTNER"):
                   complete?"A REPLAY  B HOME":"A CONTINUE"):"POWERING THE LINK");
    }

    // RELAY: two stations, a ball on an arc, the catch ring, 8 cells.
    void drawRelay(Arduino_GFX *g, const Session &s, uint32_t now) {
        const RunDesc &r = s.run();
        char t[24];
        snprintf(t, sizeof(t), "RELAY %u/3", r.segment + 1);
        topBar(g, t);
        const RelayCfg &c = config().relay;
        relayart::stars(g);
        topBar(g,t);
        const int charge = s.charge();
        for(int i=0;i<8;++i) {
            int x=4+i*15;
            if(i<charge) g->fillRect(x,15,11,5,relayart::amber);
            else g->drawRect(x,15,11,5,relayart::steel);
        }
        const int me = s.slot();
        char identity[20];
        snprintf(identity,sizeof(identity),"YOU %s",relayart::heroName(relayart::heroForSlot(me)));
        text(g,identity,4,25,relayart::heroColor(relayart::heroForSlot(me)));
        relayart::airlock(g,116,93,charge>=c.cells,charge>=c.cells?9:0);
        const int sx[2] = {22, 106};  // [0] = my station, always on the left; [1] = partner
        const int sy = 86;
        const int32_t rms = r.committed ? s.runMs(now) : -100000;
        // the ball currently in flight
        uint32_t k = s.resolved();
        if (relay::catcher(r.segment, r.first, k) == me && s.judge().nextBall() > k && s.phase() == Phase::Playing) ++k;
        const uint8_t catcher = relay::catcher(r.segment, r.first, k);
        const int32_t arr = relay::arrival(r.segment, k);
        const int32_t launch = arr - c.flight_ms;
        int32_t f = rms <= launch ? 0 : rms >= arr ? 1024 : (rms - launch) * 1024 / c.flight_ms;
        const int x0 = catcher == me ? sx[1] : sx[0], x1 = catcher == me ? sx[0] : sx[1];
        const int bx = x0 + (x1 - x0) * f / 1024;
        const int by = sy - 6 - 44 * 4 * f * (1024 - f) / (1024 * 1024);
        const bool locked = r.committed && s.judge().locked(rms);
        for(int i=0;i<2;++i) {
            relayart::platform(g,i?88:4,93,i?36:37);
            relayart::astronaut(g,sx[i],92,relayart::heroForSlot(i==0?me:(me^1)),0,false);
        }
        const int cs=catcher==me?0:1;
        const int32_t left=arr-rms;
        const bool window=left<=(int32_t)c.normal_ms && left>=-(int32_t)c.normal_ms;
        if(s.phase()==Phase::Playing && left<700 && left>-(int32_t)c.normal_ms)
            relayart::brackets(g,sx[cs],sy-6,window && !locked);
        if(s.phase()==Phase::Playing || s.phase()==Phase::Countdown) {
            g->fillCircle(bx,by,3,relayart::white);
            g->drawPixel(bx+(cs? -5:5),by,relayart::amber);
        }
        const Session::Feedback &fb=s.feedback();
        if(fb.ball!=0xffff && now-fb.at<550) {
            const char *w=fb.result==RES_PERFECT?"PERFECT +2":fb.result==RES_NORMAL?"GOOD +1":"TRY AGAIN";
            textCenter(g,w,103,fb.result==RES_MISS?col::BAD:relayart::mint);
            if(fb.result!=RES_MISS) relayart::burst(g,22,79,relayart::mint,(now-fb.at)/100);
        }
        if(s.phase()==Phase::Playing)
            drawFooter(g,locked?"WAIT":catcher!=me?"PAL CATCHES":window?"A CATCH":"WATCH THE ORB");

    }

    // BRIDGE: side view, camera follows the runner.
    void drawBridge(Arduino_GFX *g, const Session &s, uint32_t now) {
        const RunDesc &r = s.run();
        char t[24];
        snprintf(t, sizeof(t), "BRIDGE %u/3", r.segment + 1);
        relayart::stars(g);
        topBar(g, t);
        const BridgeCfg &b = config().bridge;
        const BridgeSeg &S = b.seg[r.segment];
        const BridgeState &c = s.bridge().cur();
        const uint8_t runner_slot=bridgeRunner(r.segment,r.first);
        const bool runner = runner_slot == s.slot();
        const auto runner_hero=relayart::heroForSlot(runner_slot);
        const auto builder_hero=relayart::heroForSlot(runner_slot^1);
        const int len = S.length;
        g->fillRect(2, 14, 124, 3, col::LINE);
        g->fillRect(2, 14, (int)(124 * (int64_t)(c.x < 0 ? 0 : c.x) / (len * 100)), 3, col::ACCENT);
        char identity[24];
        snprintf(identity,sizeof(identity),"%s %s",relayart::heroName(relayart::heroForSlot(s.slot())),runner?"RUN":"BUILD");
        text(g,identity,4,23,relayart::heroColor(relayart::heroForSlot(s.slot())));
        relayart::builderPortrait(g,builder_hero);
        text(g,relayart::heroName(builder_hero),98,24,relayart::heroColor(builder_hero));
        // pending (committed, not yet started) bridge -> preview on the next bridge gap
        bool pending = false;
        for (int i = 0; i < s.bridge().bridges(); ++i)
            if ((int32_t)(s.bridge().bridgeTick(i) - c.tick) > 0) pending = true;
        const int cam = c.x / 100 - 30;
        const int gy = 94;
        int next_bridge = -1;
        for (int gi = 0; gi < S.ngaps; ++gi)
            if (S.gaps[gi].kind == GAP_BRIDGE && (S.gaps[gi].x + S.gaps[gi].w) * 100 > c.x) {
                next_bridge = gi;
                break;
            }
        // ground with gaps
        int x = cam < 0 ? 0 : cam;
        relayart::platform(g,0,gy,128);
        if (cam < 0) g->fillRect(0, gy, -cam, 12, col::BG);
        for (int gi = 0; gi < S.ngaps; ++gi) {
            const Gap &gp = S.gaps[gi];
            const int x0 = gp.x - cam, x1 = gp.x + gp.w - cam;
            if (x1 < 0 || x0 > 127) continue;
            g->fillRect(x0, gy, gp.w, 12, col::BG);
            g->fillRect(x0,gy,gp.w,18,col::BG);
            if (gp.kind == GAP_BRIDGE) {
                g->drawFastVLine(x0, gy, 12, relayart::amber);
                g->drawFastVLine(x1 - 1, gy, 12, col::BAD);
                const bool covered = c.bgap == gi;
                if (covered && c.bphase == BR_DEPLOY)
                    g->fillRect(x0, gy, gp.w * c.bticks / (int)(b.deploy_ms / kTickMs), 3, kPlank);
                else if (covered && c.bphase == BR_OPEN) {
                    g->fillRect(x0, gy, gp.w, 3, kPlank);
                    // closing soon: the last 0.5 s blinks
                    const int open_ticks = b.open_ms / kTickMs;
                    if (c.bticks > open_ticks - 50 && (now / 120) % 2) g->fillRect(x0, gy, gp.w, 3, col::BAD);
                } else if (pending && gi == next_bridge && (now / 150) % 2) {
                    for(int q=0;q<gp.w;q+=6) g->drawFastHLine(x0+q,gy,3,col::ACCENT);
                }
            }
        }
        (void)x;
        const int fx = len - cam;
        if (fx >= 0 && fx < 128) {
            g->drawFastVLine(fx, gy - 22, 22, col::TEXT);
            g->fillRect(fx + 1, gy - 22, 8, 6, kGreen);
        }
        // runner
        const int ry = gy - 9 - bridgeY(c) / 100 + (c.fell ? (int)((c.tick - c.end_tick) / 2) : 0);
        if (journey_ && r.segment==0 && r.attempt==0 && r.reason==Why::None) {
            const int gate_x=-16-cam;  // world anchor: moves out of view as the runner proceeds
            if(gate_x>=-8 && gate_x<128) {
                relayart::platform(g,gate_x-10,gy,26);
                relayart::airlock(g,gate_x,gy,true,9);
            }
        }
        int runner_x=30;
        const bool arrival=journey_ && r.segment==0 && r.attempt==0 && r.reason==Why::None &&
                           (s.phase()==Phase::Preparing || s.phase()==Phase::Countdown);
        if(arrival) {
            const int32_t elapsed=3000+s.runMs(now);
            runner_x=elapsed<=0?18:elapsed>=1200?30:18+elapsed/100;
        }
        if (ry < 112) relayart::astronaut(g,runner_x,ry+9,runner_hero,now/110,bridgeY(c)>0);
        // builder state
        if (!runner) {
            const char *st = c.bphase == BR_DEPLOY ? "OPENING" : c.bphase == BR_OPEN ? "OPEN" : c.bphase == BR_COOL ? "COOLDOWN" : pending ? "COMING" : "READY";
            text(g, st, 3, 32, c.bphase == BR_IDLE && !pending ? kGreen : col::MUTED);
        }
        if (s.phase() == Phase::Playing) drawFooter(g,runner?"A JUMP":"A BUILD");
    }

    // SPLIT (chapter 1): my side only, mirrored on ECHO's board; my key lights the partner's side.
    void drawSplit(Arduino_GFX *g, const Session &s, uint32_t now) {
        const SplitCfg &c = config().split;
        const int seg = s.run().segment % kSegments, me = s.slot() & 1;
        const SplitState &st = s.split().cur();
        const Phase p = s.phase();
        relayart::Flip<Arduino_GFX> f{g, me == 1};
        relayart::stars(&f);
        char buf[28];
        if (p == Phase::RunEnd && seg == 0 && s.lastOutcome() == Outcome::SegClear) {
            const uint32_t ms = now - phase_since_;
            relayart::splitTear(&f, me, ms);
            if (ms >= 600) {
                g->fillRect(0, 114, 128, 14, relayart::dark);
                snprintf(buf, sizeof(buf), "%s?!", relayart::heroName(relayart::heroForSlot(me ^ 1)));
                textCenter(g, buf, 118, relayart::white);
            }
            return;
        }
        if (seg == 0) {
            relayart::splitCorridor(&f, st, me, st.r[0].lamp && st.r[1].lamp ? (int)((now / 50) % 3) - 1 : 0);
        } else {
            relayart::splitWorld(&f, c.sec[seg], c, st, me, now);
            relayart::splitTop(g, relayart::splitProgress(c, seg, st, 0), relayart::splitProgress(c, seg, st, 1));
            const char *need = p == Phase::Playing ? relayart::splitNeed(st, c.sec[seg], me, buf, sizeof(buf)) : "";
            if (*need) {
                const int n = 6 * (int)strlen(need);
                g->fillRect(64 - n / 2 - 2, 14, n + 3, 11, relayart::dark);
                textCenter(g, need, 16, st.r[me].stop == SS_FALLEN ? col::BAD : relayart::white);
            }
        }
        const bool hold = s.holding();
        relayart::splitKeyBar(g, me, hold);
        const char *hint = relayart::splitHint(st, me, seg, buf, sizeof(buf));
        if (*hint) {
            const int n = 6 * (int)strlen(hint);
            if (n > 96) g->fillRect(0, 116, 128, 12, relayart::dark);  // long: no stray bits of the key bar
            else g->fillRect(64 - n / 2 - 2, 117, n + 3, 10, relayart::dark);
            textCenter(g, hint, 119, hold ? relayart::heroColor(relayart::heroForSlot(me)) : relayart::white);
        }
    }

    // End of what exists of chapter 1: still apart, the seam between them.
    void drawSplitEnd(Arduino_GFX *g, const Session &s) {
        relayart::stars(g);
        relayart::platform(g, 2, 94, 54);
        relayart::platform(g, 72, 94, 54);
        for (int y = 52; y < 92; y += 6) g->fillRect(63, y, 2, 3, relayart::mint);
        relayart::astronaut(g, 46, 94, relayart::Hero::Nova);
        relayart::Flip<Arduino_GFX> f{g, true};
        relayart::astronaut(&f, 46, 94, relayart::Hero::Echo);  // faces the seam too
        textCenter(g, "PART 1 CLEAR", 8, relayart::white);
        textCenter(g, "SECTIONS 3-5 SOON", 21, relayart::mint);
        char line[24];
        const uint32_t ms = s.clearMs();  // set by the host when the RunEnd banner ends
        const char *you = relayart::heroName(relayart::heroForSlot(s.slot()));
        if (s.phase() == Phase::RunEnd) snprintf(line, sizeof(line), "YOU: %s", you);
        else snprintf(line, sizeof(line), "%u:%02u  YOU: %s", (unsigned)(ms / 60000), (unsigned)(ms / 1000 % 60), you);
        textCenter(g, line, 34, relayart::heroColor(relayart::heroForSlot(s.slot())));
        if (s.linkLost()) {
            textCenter(g, "PARTNER OFFLINE", 44, col::BAD);
            drawFooter(g, "HOLD B TO LEAVE");
            return;
        }
        const bool lobby = s.phase() == Phase::Lobby;
        const bool mine = s.ready() & (1 << s.slot()), pal = s.ready() & (1 << (s.slot() ^ 1));
        drawFooter(g, !lobby ? "WELL DONE" : mine ? (pal ? "STARTING..." : "WAIT FOR PARTNER") : "A REPLAY  B HOME");
    }

    void card(Arduino_GFX *g, int y, int h) const {
        g->fillRoundRect(8, y, 112, h, 6, col::CARD);
        g->drawRoundRect(8, y, 112, h, 6, col::ACCENT);
    }

    void drawOverlay(Arduino_GFX *g, const Session &s, uint32_t now) {
        char line[32];
        const Phase p = s.phase();
        if (s.linkLost()) {
            card(g, 40, 44);
            textCenter(g, "LINK LOST", 48, col::BAD, 1);
            snprintf(line, sizeof(line), "%us - waiting", (unsigned)(s.lostFor(now) / 1000));
            textCenter(g, line, 62, col::MUTED);
            textCenter(g, "HOLD B TO LEAVE", 72, col::MUTED);
            return;
        }
        if (s.frozen() && p == Phase::Playing) {
            g->fillRect(0, 117, 128, 11, col::BG);
            textCenter(g, "SYNC...", 119, col::ACCENT);
            return;
        }
        if (s.run().level == LEVEL_SPLIT && (p == Phase::Preparing || p == Phase::Countdown)) {
            static const char *const kTitle[kSegments] = {"CHAPTER 1", "1  HOLD", "2  LET GO"};
            static const char *const kSub[kSegments] = {"THE SPLIT", "my A key helps you", "hold - or let go?"};
            const RunDesc &r = s.run();
            g->fillRect(0, 30, 128, 50, relayart::dark);
            g->drawFastHLine(0, 30, 128, relayart::steel);
            g->drawFastHLine(0, 79, 128, relayart::steel);
            textCenter(g, kTitle[r.segment % kSegments], 35, relayart::white);
            textCenter(g, kSub[r.segment % kSegments], 47, relayart::mint);
            if (p == Phase::Preparing) {
                textCenter(g, "GET READY", 62, col::MUTED);
            } else {
                const int32_t left = -s.runMs(now);
                snprintf(line, sizeof(line), "%s%d", r.attempt ? "RETRY " : r.reason != Why::None ? "RESUME " : "",
                         left > 0 ? (int)(left / 1000 + 1) : 1);
                textCenter(g, line, 62, relayart::white, r.attempt || r.reason != Why::None ? 1 : 2);
            }
            return;
        }
        if (s.run().level == LEVEL_SPLIT && p == Phase::RunEnd && s.lastOutcome() == Outcome::SegClear &&
            s.run().segment == 0)
            return;  // the corridor tears (drawn by drawSplit)
        if (p == Phase::Preparing) {
            card(g, 44, 30);
            textCenter(g, "GET READY", 55, col::TEXT);
        } else if (p == Phase::Countdown) {
            if(journey_ && s.run().attempt==0 && s.run().reason==Why::None) {
                const int32_t left=-s.runMs(now);
                snprintf(line,sizeof(line),"%d",left>0?(int)(left/1000+1):1);
                textCenter(g,line,55,relayart::white,2);
                return;
            }
            const int32_t left = -s.runMs(now);
            snprintf(line, sizeof(line), "%d", (int)(left / 1000 + 1));
            card(g, 40, 40);
            textCenter(g, line, 48, col::ACCENT, 3);
            const RunDesc &r = s.run();
            if (r.attempt) textCenter(g, "RETRY", 72, col::MUTED);
            else if (r.reason != Why::None) textCenter(g, "RESUME", 72, col::MUTED);
        } else if (p == Phase::RunEnd) {
            const Outcome o = s.lastOutcome();
            if(journey_ && o==Outcome::LevelClear) {
                drawChapterScene(g,s,now,s.run().level!=LEVEL_RELAY);
                return;
            }
            const char *w = o == Outcome::Miss ? "MISSED" : o == Outcome::Fall ? "FELL" : o == Outcome::SegClear ? "SECTION CLEAR" : "DOOR OPEN!";
            card(g, 44, 30);
            textCenter(g, w, 50, o == Outcome::Miss || o == Outcome::Fall ? col::BAD : kGreen);
            textCenter(g, o == Outcome::Miss || o == Outcome::Fall ? "back to checkpoint" : "", 62, col::MUTED);
        } else if (p == Phase::Paused) {
            card(g, 32, 62);
            const Why why = s.pauseWhy();
            textCenter(g, why == Why::Link ? "LINK BACK" : why == Why::Sync ? "RESYNC" : "PAUSED", 38, col::ACCENT);
            const char *by = s.pausedBy() == s.slot() ? "by you" : "by partner";
            snprintf(line, sizeof(line), "%s%s", why == Why::Alert ? "alert " : "", why == Why::Sync ? "please wait" : by);
            textCenter(g, line, 50, col::MUTED);
            const uint8_t me = (uint8_t)(1 << s.slot()), pal = (uint8_t)(1 << (s.slot() ^ 1));
            snprintf(line, sizeof(line), "YOU %s  PAL %s", s.ready() & me ? "OK" : "--", s.ready() & pal ? "OK" : "--");
            textCenter(g, line, 64, col::TEXT);
            if (why != Why::Sync) textCenter(g, "A or B: READY", 78, col::MUTED);
        } else if (p == Phase::LevelClear) {
            if(journey_) {drawChapterScene(g,s,now,s.run().level!=LEVEL_RELAY);return;}
            card(g, 30, 66);
            textCenter(g, "CLEAR!", 36, kGreen, 2);
            const uint32_t ms = s.clearMs();
            snprintf(line, sizeof(line), "%u:%02u.%u", (unsigned)(ms / 60000), (unsigned)(ms / 1000 % 60),
                     (unsigned)(ms / 100 % 10));
            textCenter(g, line, 58, col::TEXT);
            const sys::CoopMode m = sys::coopMode();
            textCenter(g, m == sys::CoopMode::Radio ? "DUO RESULT" : m == sys::CoopMode::Practice ? "PRACTICE - NOT SAVED" : "TEST LINK - NOT SAVED",
                       74, m == sys::CoopMode::Radio ? col::OK : col::ACCENT);
        }
    }

    bool journey_=false, reconnect_attempted_=false;
    uint32_t auto_ready_session_=0, transition_at_=0, phase_since_=0;
    uint16_t hold_epoch_=0xffff;
    Page page_ = Page::Menu;
    sys::CoopMode mode_ = sys::CoopMode::Off;
    int sel_ = 0, peer_sel_ = 0, row_ = 0;
    bool closing_ = false, covered_ = false;
    Phase last_phase_ = Phase::Idle;
    uint32_t last_fb_ = 0;
    // perf window
    uint32_t perf_seq_ = 0, win_start_ = 0, win_frames_ = 0, win_render_max_ = 0, win_flush_max_ = 0, win_lat_max_ = 0;
    bool win_paused_ = false, have_frame_ = false, have_pending_ = false, frame_edge_valid_ = false;
    uint32_t pending_edge_ = 0, frame_edge_ = 0, prev_end_ = 0;
};

}  // namespace

Screen *makeCoop(int start) { return new CoopScreen(start); }

}  // namespace ui
