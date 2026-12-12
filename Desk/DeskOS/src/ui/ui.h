// System UI: screen stack, input routing, overlays, idle dimming.
// Loop task only.
//
// Keys (same everywhere; B long is always "back / exit"):
//   system screens: A click = open/confirm, A long = previous item,
//                   B click = next item,    B long = back
//   mini-apps:      A down/up/click/long and B click go to the app;
//                   holding B for 1 s exits the app (the app cannot block it)
//   native games (Screen::rawKeys): A down/up and B click go to the screen
//                   (no A click/long, so one press never acts twice); B held
//                   for 1 s is delivered as B Long (exit), as in mini-apps
#pragma once

#include <Arduino_GFX_Library.h>
#include <stdint.h>
#include "../core/led_fx.h"

namespace ui {

enum class Key : uint8_t { A, B };
enum class Ev : uint8_t { Down, Up, Click, Long };
struct Event {
    Key key;
    Ev ev;
    uint32_t t;  // edge time (ms)
};

class Screen {
public:
    virtual ~Screen() {}
    virtual const char *name() const = 0;
    virtual void enter() {}
    virtual void leave() {}
    virtual void event(const Event &e) = 0;
    virtual void tick(uint32_t now) { (void)now; }
    virtual void render(Arduino_GFX *g, uint32_t now) = 0;
    virtual bool isApp() const { return false; }
    virtual uint32_t refreshMs() const { return 0; }  // periodic redraw interval (0 = on change only)
    virtual bool ledFx(desk::FxSpec *out, uint32_t now) const { return false; }
    virtual int ledSlot() const { return -1; }         // system LED marker
    virtual bool rawKeys() const { return false; }     // native game: see the key table above
};

void begin();
void push(Screen *s);
void pop();                     // deletes the top screen (never the root)
void replace(Screen *s);        // pop + push
void home();                    // back to the root (launcher)
Screen *top();
void dirty();
void loop(uint32_t now);
void toast(const char *text, uint32_t ms = 2200);
void showPairCode();
void wake();                    // reset the idle timer (e.g. remote activity)
bool dimmed();
void powerStatus();
void powerTest(bool sleep); // serial-only accelerated policy test, timer wake after 2s
void applySettings();
void injectKey(char key, char kind);  // serial / HTTP: 'a'|'b' x 'c'lick|'l'ong|'d'own|'u'p

// ---- theme ----
namespace col {
constexpr uint16_t BG = 0x0844;      // deep navy
constexpr uint16_t CARD = 0x18C8;
constexpr uint16_t LINE = 0x2969;
constexpr uint16_t TEXT = 0xFFFF;
constexpr uint16_t MUTED = 0x9D17;
constexpr uint16_t ACCENT = 0xFEA9;  // gold
constexpr uint16_t OK = 0x6E91;
constexpr uint16_t BAD = 0xFB4B;
constexpr uint16_t BLUE = 0x3BDA;
}  // namespace col

void drawHeader(Arduino_GFX *g, const char *title);
void drawFooter(Arduino_GFX *g, const char *hint);
void text(Arduino_GFX *g, const char *s, int x, int y, uint16_t c, int size = 1);
void textCenter(Arduino_GFX *g, const char *s, int y, uint16_t c, int size = 1);
// Word-wraps into lines of `cols` characters; returns lines drawn.
int textWrap(Arduino_GFX *g, const char *s, int x, int y, int cols, int max_lines, uint16_t c);
void drawList(Arduino_GFX *g, const char *const *rows, const char *const *right, int n, int sel, int y0,
              int visible);

}  // namespace ui
