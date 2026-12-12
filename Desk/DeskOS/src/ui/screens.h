// Screen factories. Each returns a heap object owned by the screen stack.
#pragma once

#include "ui.h"

namespace ui {

Screen *makeLauncher();
Screen *makeAppList(const char *category, const char *title);
Screen *makeError(const char *title, const char *app_id, const char *msg);
Screen *makeNotice(const char *title, const char *body);
Screen *makeSettings();
Screen *makeWifiInfo();
Screen *makeAbout();
Screen *makeClock();
Screen *makeResetRecovery();
Screen *makeTimer();
void showTimerAlarm();
Screen *makeStore();
Screen *makeCatalogBrowse();  // phase G: signed online catalog
// Star Relay co-op game: 0 menu, 1 practice, 2 radio search, 3 USB test link.
Screen *makeCoop(int start = 0);

// Launches an installed app (checks the crash counter first) and pushes the
// app screen, or an error screen if it fails to start.
void launchApp(const char *id, bool confirmed = false);

// Cached list of installed apps for the launcher and lists.
struct AppEntry {
    char id[41];
    char name[17];
    char version[16];
    char category[8];
    uint16_t color;
    uint8_t crashes;
    bool led;
};
void appsReload();
uint32_t appsGeneration();  // bumps on every reload
int appsCount();
const AppEntry *appAt(int i);
const AppEntry *appFind(const char *id);

// Icon helpers shared by screens (drawn with primitives, no bitmaps).
enum class Icon : uint8_t { Clock, Timer, Games, Apps, Store, Settings, Letter };
void drawIcon(Arduino_GFX *g, Icon ic, int cx, int cy, int size, uint16_t fg, char letter = 0);

}  // namespace ui
