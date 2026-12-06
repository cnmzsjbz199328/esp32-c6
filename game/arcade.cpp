#include "arcade.h"

#include <Arduino.h>
#include <Preferences.h>
#include <esp_system.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace arcade {
namespace {

constexpr int kW = 128;
constexpr int kH = 128;
constexpr int kGround = 105;
constexpr int kDinoX = 18;
constexpr int kPlaneX = 20;
constexpr uint32_t kFrameMs = 33;

uint16_t rgb(uint8_t r, uint8_t g, uint8_t b) {
    return (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
}

const uint16_t kBlack = rgb(5, 7, 18);
const uint16_t kPanel = rgb(18, 25, 46);
const uint16_t kWhite = rgb(245, 245, 250);
const uint16_t kMuted = rgb(174, 190, 215);
const uint16_t kGold = rgb(255, 211, 82);
const uint16_t kRed = rgb(245, 88, 76);
const uint16_t kGreen = rgb(120, 205, 95);
const uint16_t kGreenDark = rgb(27, 65, 39);

Arduino_GFX *s_gfx = nullptr;
Arduino_Canvas *s_canvas = nullptr;
Preferences s_prefs;

enum class Game : uint8_t { Dino, Plane };
enum class Scene : uint8_t { Menu, Play, Pause, Crash, Over };
enum class ThingKind : uint8_t {
    Rock,
    Boulder,
    Bush,
    Post,
    Pair,
    Pit,
    Egg,
    Balloon,
    Bird,
    Coin,
    Spike
};

struct Thing {
    ThingKind kind;
    float x;
    float y;
    float base_y;
    float phase;
    int w;
    int h;
    bool from_top;
    bool active;
};

struct Spark {
    float x;
    float y;
    float vx;
    float vy;
    uint8_t life;
};

constexpr int kThingCount = 18;
constexpr int kSparkCount = 20;
Thing s_things[kThingCount];
Spark s_sparks[kSparkCount];
int s_spark_count = 0;

Game s_game = Game::Dino;
Scene s_scene = Scene::Menu;
uint8_t s_selected = 0;
bool s_plus_down = false;
bool s_dino_air = false;
bool s_plane_ready = false;
uint32_t s_frame = 0;
uint32_t s_scene_age_ms = 0;
uint32_t s_dino_high = 0;
uint32_t s_plane_high = 0;

float s_dino_y = (float)kGround;
float s_dino_vy = 0;
float s_dino_speed = 2.2f;
float s_dino_score = 0;
float s_dino_distance = 0;
float s_dino_next_spawn = 86;
uint16_t s_dino_eggs = 0;
int s_dino_jump_buffer = 0;
uint32_t s_dino_play_frames = 0;

float s_plane_y = 61;
float s_plane_vy = 0;
float s_plane_speed = 1.9f;
float s_plane_score = 0;
float s_plane_distance = 0;
float s_plane_next_thing = 180;
uint16_t s_plane_coins = 0;
uint32_t s_plane_play_frames = 0;
int s_plane_ready_frames = 0;

float clampf(float value, float lo, float hi) {
    return value < lo ? lo : value > hi ? hi : value;
}

void clear_things() {
    for (Thing &t : s_things) t.active = false;
}

Thing *add_thing(ThingKind kind, float x, float y, int w, int h, bool from_top = false) {
    for (Thing &t : s_things) {
        if (!t.active) {
            t = {kind, x, y, y, (float)random(0, 60), w, h, from_top, true};
            return &t;
        }
    }
    return nullptr;
}

void draw_text(const char *text, int x, int y, uint16_t color, uint8_t size = 1) {
    if (!s_gfx) return;
    s_gfx->setTextWrap(false);
    s_gfx->setTextSize(size);
    s_gfx->setTextColor(color);
    s_gfx->setCursor(x, y);
    s_gfx->print(text);
}

void draw_centered(const char *text, int y, uint16_t color, uint8_t size = 1) {
    const int width = (int)strlen(text) * 6 * size;
    draw_text(text, (kW - width) / 2, y, color, size);
}

uint16_t blend(uint16_t a, uint16_t b, float t) {
    const uint8_t ar = (uint8_t)(((a >> 11) & 0x1F) * 255 / 31);
    const uint8_t ag = (uint8_t)(((a >> 5) & 0x3F) * 255 / 63);
    const uint8_t ab = (uint8_t)((a & 0x1F) * 255 / 31);
    const uint8_t br = (uint8_t)(((b >> 11) & 0x1F) * 255 / 31);
    const uint8_t bg = (uint8_t)(((b >> 5) & 0x3F) * 255 / 63);
    const uint8_t bb = (uint8_t)((b & 0x1F) * 255 / 31);
    return rgb((uint8_t)(ar + (br - ar) * t), (uint8_t)(ag + (bg - ag) * t),
               (uint8_t)(ab + (bb - ab) * t));
}

void draw_gradient(uint16_t top, uint16_t bottom) {
    for (int y = 0; y < kH; y += 8) {
        const float t = (float)y / (kH - 1);
        s_gfx->fillRect(0, y, kW, 8, blend(top, bottom, t));
    }
}

bool overlaps(float ax0, float ay0, float ax1, float ay1, float bx0, float by0, float bx1, float by1) {
    return ax0 < bx1 && bx0 < ax1 && ay0 < by1 && by0 < ay1;
}

void save_high_score(uint32_t score) {
    uint32_t &best = (s_game == Game::Dino) ? s_dino_high : s_plane_high;
    if (score <= best) return;
    best = score;
    s_prefs.putUInt((s_game == Game::Dino) ? "dino" : "plane", best);
}

void finish_game() {
    save_high_score((uint32_t)s_plane_score);
    s_scene = Scene::Over;
    s_scene_age_ms = 0;
}

void game_over_dino() {
    save_high_score((uint32_t)s_dino_score);
    s_scene = Scene::Over;
    s_scene_age_ms = 0;
}

void start_game(Game game, bool button_held) {
    s_game = game;
    s_scene = Scene::Play;
    s_scene_age_ms = 0;
    s_frame = 0;
    clear_things();
    s_spark_count = 0;

    if (game == Game::Dino) {
        s_dino_y = (float)kGround;
        s_dino_vy = 0;
        s_dino_air = false;
        s_dino_speed = 2.2f;
        s_dino_score = 0;
        s_dino_distance = 0;
        s_dino_next_spawn = 86;
        s_dino_eggs = 0;
        s_dino_jump_buffer = button_held ? 5 : 0;
        s_dino_play_frames = 0;
    } else {
        s_plane_y = 61;
        s_plane_vy = 0;
        s_plane_speed = 1.9f;
        s_plane_score = 0;
        s_plane_distance = 0;
        s_plane_next_thing = 180;
        s_plane_coins = 0;
        s_plane_play_frames = 0;
        s_plane_ready_frames = 0;
        s_plane_ready = !button_held;
    }
}

void return_to_menu() {
    s_scene = Scene::Menu;
    s_scene_age_ms = 0;
    clear_things();
    s_spark_count = 0;
}

// ---- dinosaur runner -------------------------------------------------------

void spawn_dino() {
    const uint32_t score = (uint32_t)s_dino_score;
    ThingKind eligible[7] = {ThingKind::Rock, ThingKind::Bush};
    int count = 2;
    if (score >= 30) eligible[count++] = ThingKind::Boulder;
    if (score >= 60) eligible[count++] = ThingKind::Pit;
    if (score >= 90) eligible[count++] = ThingKind::Post;
    if (score >= 220) eligible[count++] = ThingKind::Pair;

    const ThingKind kind = eligible[random(0, count)];
    int w = 10, h = 8;
    if (kind == ThingKind::Boulder) { w = 14; h = 8; }
    if (kind == ThingKind::Bush) { w = 10; h = 11; }
    if (kind == ThingKind::Post) { w = 8; h = 17; }
    if (kind == ThingKind::Pair) { w = 23; h = 9; }
    if (kind == ThingKind::Pit) { w = random(13, 19); h = 0; }

    add_thing(kind, kW + 4, (float)(kGround - h), w, h);
    if (random(0, 100) < 35) {
        add_thing(ThingKind::Egg, kW + w + random(22, 41), (float)random(47, 76), 7, 8);
    }

    const float full_air_frames = 2.0f * 5.2f / 0.42f;
    const float gap = s_dino_speed * full_air_frames * 0.55f + 27 + w;
    const float variation = 38.0f - fminf(22.0f, s_dino_score / 12.0f);
    s_dino_next_spawn = gap + random(0, (long)variation);
}

bool dino_over_pit() {
    for (const Thing &t : s_things) {
        if (t.active && t.kind == ThingKind::Pit &&
            t.x + 1 <= kDinoX + 6 && kDinoX + 13 <= t.x + t.w - 1) {
            return true;
        }
    }
    return false;
}

void dino_collide() {
    const float top = s_dino_y - 15;
    const float left = kDinoX + 4;
    const float right = kDinoX + 16;
    for (Thing &t : s_things) {
        if (!t.active || t.kind == ThingKind::Pit) continue;
        const int inset = (t.kind == ThingKind::Post) ? 1 : 2;
        const float tx0 = t.x + ((t.kind == ThingKind::Egg) ? 0 : inset);
        const float tx1 = t.x + t.w - ((t.kind == ThingKind::Egg) ? 0 : inset);
        const float ty0 = t.y + ((t.kind == ThingKind::Egg) ? 0 : 2);
        const float ty1 = t.y + t.h;
        if (!overlaps(left, top, right, s_dino_y - 1, tx0, ty0, tx1, ty1)) continue;
        if (t.kind == ThingKind::Egg) {
            t.active = false;
            ++s_dino_eggs;
            s_dino_score += 25;
        } else {
            s_dino_vy = -2.5f;
            game_over_dino();
            return;
        }
    }
}

void tick_dino() {
    ++s_dino_play_frames;
    s_dino_speed = fminf(4.6f, 2.2f + (s_dino_play_frames / 30.0f) * 0.035f);
    s_dino_distance += s_dino_speed;
    s_dino_score += s_dino_speed / 6.0f;

    for (Thing &t : s_things) {
        if (t.active) t.x -= s_dino_speed;
        if (t.active && t.x + t.w < -4) t.active = false;
    }
    s_dino_next_spawn -= s_dino_speed;
    if (s_dino_next_spawn <= 0) spawn_dino();

    if (!s_dino_air && s_dino_jump_buffer > 0) {
        s_dino_vy = -5.2f;
        s_dino_air = true;
        s_dino_jump_buffer = 0;
    } else if (s_dino_jump_buffer > 0) {
        --s_dino_jump_buffer;
    }

    if (s_dino_air) {
        // Releasing the key shortens the jump; holding it keeps the full arc.
        if (!s_plus_down && s_dino_vy < -3.0f) s_dino_vy = -3.0f;
        s_dino_vy += 0.42f;
        s_dino_y += s_dino_vy;
        if (s_dino_y >= kGround) {
            if (!dino_over_pit()) {
                s_dino_y = (float)kGround;
                s_dino_vy = 0;
                s_dino_air = false;
            } else if (s_dino_y > kGround + 3) {
                game_over_dino();
                return;
            }
        }
    } else if (dino_over_pit()) {
        game_over_dino();
        return;
    }
    dino_collide();
}

void draw_rock(int x, int y, int w, int h) {
    s_gfx->fillCircle(x + w / 2, y + h - 2, h / 2 + 1, rgb(58, 47, 48));
    s_gfx->fillCircle(x + w / 2, y + h - 3, h / 2, rgb(147, 126, 116));
    s_gfx->drawFastHLine(x + 2, y + 2, 3, rgb(203, 184, 166));
    s_gfx->drawPixel(x + w - 3, y + h - 3, rgb(93, 74, 70));
}

void draw_dino(int x, int y, bool airborne, bool hit, uint32_t frame) {
    const uint16_t body = hit ? rgb(174, 90, 70) : kGreen;
    // Tail, body, neck, and head with a dark one-pixel outline.
    s_gfx->fillTriangle(x + 1, y + 10, x + 7, y + 8, x + 5, y + 15, kGreenDark);
    s_gfx->fillTriangle(x + 2, y + 10, x + 6, y + 9, x + 5, y + 13, body);
    s_gfx->fillCircle(x + 9, y + 10, 7, kGreenDark);
    s_gfx->fillCircle(x + 9, y + 10, 6, body);
    s_gfx->fillRect(x + 11, y + 5, 6, 8, body);
    s_gfx->fillCircle(x + 15, y + 6, 5, kGreenDark);
    s_gfx->fillCircle(x + 15, y + 6, 4, body);
    s_gfx->fillRect(x + 12, y + 3, 4, 5, body);
    // Three orange plates along the back.
    s_gfx->fillTriangle(x + 4, y + 7, x + 7, y + 7, x + 6, y + 3, rgb(255, 165, 60));
    s_gfx->fillTriangle(x + 8, y + 5, x + 11, y + 6, x + 10, y + 2, rgb(255, 165, 60));
    s_gfx->fillTriangle(x + 12, y + 5, x + 14, y + 5, x + 13, y + 2, rgb(255, 165, 60));
    // Pale belly and cheek.
    s_gfx->drawFastHLine(x + 7, y + 12, 6, rgb(210, 240, 165));
    s_gfx->drawFastHLine(x + 9, y + 11, 4, rgb(210, 240, 165));
    s_gfx->drawPixel(x + 17, y + 8, rgb(255, 140, 150));
    // Legs alternate while running.
    const bool leg = ((frame / 4) & 1) != 0;
    if (airborne) {
        s_gfx->fillRect(x + 6, y + 14, 2, 3, rgb(80, 160, 70));
        s_gfx->fillRect(x + 11, y + 14, 2, 3, body);
    } else {
        s_gfx->fillRect(x + (leg ? 6 : 5), y + 14, 2, leg ? 2 : 4, rgb(80, 160, 70));
        s_gfx->fillRect(x + (leg ? 10 : 11), y + 14, 2, leg ? 4 : 3, body);
    }
    if (hit) {
        s_gfx->drawLine(x + 13, y + 4, x + 16, y + 7, kBlack);
        s_gfx->drawLine(x + 16, y + 4, x + 13, y + 7, kBlack);
    } else {
        s_gfx->fillRect(x + 14, y + 4, 2, 2, kWhite);
        s_gfx->drawPixel(x + 15, y + 4, kBlack);
    }
}

void draw_dino_thing(const Thing &t) {
    const int x = (int)t.x;
    const int y = (int)t.y;
    switch (t.kind) {
        case ThingKind::Rock:
            draw_rock(x, y, t.w, t.h);
            break;
        case ThingKind::Boulder:
            draw_rock(x, y, t.w, t.h);
            s_gfx->drawFastHLine(x + 8, y + 4, 3, rgb(185, 165, 150));
            break;
        case ThingKind::Bush:
            s_gfx->fillCircle(x + 5, y + 8, 5, rgb(20, 60, 30));
            s_gfx->fillCircle(x + 5, y + 7, 4, rgb(60, 150, 70));
            s_gfx->fillTriangle(x + 1, y + 7, x + 4, y + 7, x + 2, y + 2, rgb(60, 150, 70));
            s_gfx->fillTriangle(x + 5, y + 5, x + 8, y + 5, x + 7, y, rgb(60, 150, 70));
            s_gfx->drawPixel(x + 5, y + 3, rgb(135, 210, 95));
            break;
        case ThingKind::Post:
            s_gfx->fillRect(x, y, t.w, t.h, rgb(70, 40, 35));
            s_gfx->fillRect(x + 2, y + 3, t.w - 4, t.h - 3, rgb(170, 120, 95));
            s_gfx->fillCircle(x + t.w / 2, y + 2, 4, rgb(190, 140, 110));
            s_gfx->drawFastVLine(x + 2, y + 4, t.h - 5, rgb(205, 160, 125));
            for (int yy = y + 7; yy < y + t.h - 1; yy += 4)
                s_gfx->drawFastHLine(x + 2, yy, t.w - 4, rgb(140, 95, 75));
            break;
        case ThingKind::Pair:
            draw_rock(x, y, 10, t.h);
            draw_rock(x + 13, y, 10, t.h);
            break;
        case ThingKind::Pit:
            s_gfx->fillRect(x, kGround, t.w, kH - kGround, rgb(40, 16, 22));
            s_gfx->fillRect(x + 1, kH - 6, t.w - 2, 6, rgb(225, 80, 30));
            for (int px = x + 2; px < x + t.w - 2; px += 4)
                if (((px + (int)(s_frame / 3)) & 3) < 2)
                    s_gfx->drawPixel(px, kH - 6, rgb(255, 205, 70));
            break;
        case ThingKind::Egg: {
            const int bob = (int)(1.2f * sinf(s_frame / 6.0f + t.x / 9.0f));
            s_gfx->fillCircle(x + 3, y + 4 + bob, 4, rgb(150, 110, 60));
            s_gfx->fillCircle(x + 3, y + 4 + bob, 3, rgb(250, 235, 190));
            s_gfx->drawPixel(x + 2, y + 2 + bob, rgb(255, 255, 240));
            s_gfx->drawPixel(x + 4, y + 5 + bob, rgb(110, 190, 220));
            break;
        }
        default:
            break;
    }
}

void draw_dino_scene() {
    draw_gradient(rgb(28, 26, 70), rgb(255, 190, 120));
    // A few stars and a low sun over scrolling volcanic ridges.
    static const uint8_t stars[][2] = {{8, 10}, {25, 22}, {46, 7}, {72, 16}, {89, 9}, {117, 20}, {35, 31}};
    for (uint8_t i = 0; i < sizeof(stars) / sizeof(stars[0]); ++i) {
        s_gfx->drawPixel(stars[i][0], stars[i][1], rgb(205, 200, 230));
    }
    s_gfx->fillCircle(96, 61, 12, rgb(255, 200, 120));
    s_gfx->fillCircle(96, 61, 9, rgb(255, 228, 150));

    const int shift = (int)(s_dino_distance / 7) % 80;
    s_gfx->fillTriangle(-30 - shift, kGround, 35 - shift, 61, 99 - shift, kGround, rgb(84, 50, 100));
    s_gfx->fillTriangle(35 - shift, kGround, 92 - shift, 72, 154 - shift, kGround, rgb(72, 43, 91));
    s_gfx->fillTriangle(94 - shift, kGround, 149 - shift, 66, 201 - shift, kGround, rgb(84, 50, 100));
    s_gfx->drawFastHLine(0, kGround, kW, rgb(210, 155, 95));
    s_gfx->fillRect(0, kGround + 1, kW, kH - kGround - 1, rgb(140, 90, 55));
    s_gfx->drawFastHLine(0, kGround + 2, kW, rgb(172, 118, 70));
    for (int x = 0; x < kW; ++x) {
        const int world = x + (int)s_dino_distance;
        if ((world * 17) % 37 == 0) s_gfx->drawPixel(x, 115 + (world % 9), rgb(105, 65, 40));
        if ((world * 11) % 53 == 0) s_gfx->drawPixel(x, 121 - (world % 7), rgb(176, 126, 86));
    }

    for (const Thing &t : s_things) if (t.active) draw_dino_thing(t);
    if (s_scene != Scene::Over || s_dino_y < kH) {
        draw_dino(kDinoX, (int)s_dino_y - 18, s_dino_air, s_scene == Scene::Over, s_frame);
    }
}

// ---- airplane flyer --------------------------------------------------------

float valley_center(float world_x) {
    return 64.0f + 12.0f * sinf(world_x * 0.010f) + 8.0f * sinf(world_x * 0.026f + 1.2f);
}

float valley_gap(float world_x) {
    return fmaxf(42.0f, 84.0f - fmaxf(0.0f, world_x) * 0.010f);
}

int tree_height(float world_x) {
    const int wx = (int)floorf(fmaxf(0.0f, world_x));
    const int segment = wx / 9;
    const int local = wx % 9;
    const int peak = 2 + ((segment * 7) % 4);
    return peak > abs(local - 4) ? peak - abs(local - 4) : 0;
}

float valley_top(float world_x) {
    const float puff = 1.5f + 1.5f * sinf(world_x / 5.0f) * cosf(world_x / 13.0f);
    const float top = valley_center(world_x) - valley_gap(world_x) * 0.5f + puff;
    return clampf(roundf(top), 12.0f, 109.0f);
}

float valley_base_bottom(float world_x) {
    return valley_center(world_x) + valley_gap(world_x) * 0.5f;
}

float valley_bottom(float world_x) {
    return clampf(roundf(valley_base_bottom(world_x) - tree_height(world_x)), 18.0f, 124.0f);
}

void spawn_plane_things() {
    const float x = kW + 6;
    const float world_x = s_plane_distance + x;
    const float top = valley_top(world_x);
    const float bottom = valley_bottom(world_x);
    const int roll = random(0, 100);

    if (s_plane_distance > 550 && roll < 24) {
        const bool near_top = random(0, 2) == 0;
        const float y = near_top ? top + 5 : bottom - 19;
        add_thing(ThingKind::Balloon, x, y, 11, 15);
    } else if (s_plane_distance > 1100 && roll < 47) {
        add_thing(ThingKind::Bird, x, random((long)top + 8, (long)bottom - 10), 9, 6);
    } else if (s_plane_distance > 800 && roll < 67) {
        const bool from_top = random(0, 2) == 0;
        const int h = random(9, 17);
        add_thing(ThingKind::Spike, x, 0, 16, h, from_top);
    } else {
        const int count = random(3, 6);
        for (int i = 0; i < count; ++i) {
            const float wx = world_x + i * 11;
            add_thing(ThingKind::Coin, x + i * 11, valley_center(wx) - 4, 7, 8);
        }
    }
    s_plane_next_thing = (float)random(78, 142);
}

void trigger_plane_crash() {
    if (s_scene != Scene::Play) return;
    save_high_score((uint32_t)s_plane_score);
    s_scene = Scene::Crash;
    s_scene_age_ms = 0;
    s_spark_count = kSparkCount;
    for (Spark &p : s_sparks) {
        const float angle = (float)random(0, 628) / 100.0f;
        const float speed = (float)random(5, 24) / 10.0f;
        p = {kPlaneX + 10.0f, s_plane_y + 6.0f, cosf(angle) * speed, sinf(angle) * speed,
             (uint8_t)random(12, 24)};
    }
}

void collide_plane() {
    const float y0 = s_plane_y + 4;
    const float y1 = s_plane_y + 10;
    for (int x = kPlaneX + 3; x <= kPlaneX + 16; x += 3) {
        const float wx = s_plane_distance + x;
        if (y0 < valley_top(wx) || y1 > valley_bottom(wx)) {
            trigger_plane_crash();
            return;
        }
    }

    for (Thing &t : s_things) {
        if (!t.active) continue;
        if (t.kind == ThingKind::Spike) {
            if (!overlaps(kPlaneX + 3, y0, kPlaneX + 16, y1, t.x, 0, t.x + t.w, kH)) continue;
            const float spike_world_x = s_plane_distance + t.x + t.w / 2;
            if (t.from_top && y0 < valley_top(spike_world_x) + t.h) {
                trigger_plane_crash();
                return;
            }
            if (!t.from_top && y1 > valley_bottom(spike_world_x) - t.h) {
                trigger_plane_crash();
                return;
            }
            continue;
        }

        const bool coin = t.kind == ThingKind::Coin;
        const float left = coin ? kPlaneX + 1 : kPlaneX + 3;
        const float right = coin ? kPlaneX + 19 : kPlaneX + 16;
        const float top = coin ? s_plane_y + 1 : s_plane_y + 4;
        const float bottom = coin ? s_plane_y + 12 : s_plane_y + 10;
        const float inset = coin ? 0 : 1;
        if (!overlaps(left, top, right, bottom, t.x + inset, t.y + inset,
                      t.x + t.w - inset, t.y + t.h - inset)) {
            continue;
        }
        if (coin) {
            t.active = false;
            ++s_plane_coins;
            s_plane_score += 10;
        } else {
            trigger_plane_crash();
            return;
        }
    }
}

void tick_plane() {
    ++s_plane_play_frames;
    s_plane_speed = fminf(2.9f, 1.9f + (s_plane_play_frames / 30.0f) * 0.02f);
    s_plane_distance += s_plane_speed;
    s_plane_score += s_plane_speed / 6.0f;

    if (s_plane_ready) {
        ++s_plane_ready_frames;
        s_plane_vy = 0;
        if (s_plus_down || s_plane_ready_frames > 45) s_plane_ready = false;
    } else {
        const float target_vy = s_plus_down ? -1.8f : 1.5f;
        s_plane_vy += (target_vy - s_plane_vy) * 0.15f;
        s_plane_y += s_plane_vy;
    }

    for (Thing &t : s_things) {
        if (!t.active) continue;
        t.phase += 1;
        t.x -= s_plane_speed + (t.kind == ThingKind::Bird ? 0.9f : 0);
        if (t.kind == ThingKind::Bird) t.y = t.base_y + 2.0f * sinf(t.phase / 5.0f);
        if (t.kind == ThingKind::Balloon) t.y = t.base_y + 2.5f * sinf(t.phase / 18.0f);
        if (t.x + t.w < -2) t.active = false;
    }
    s_plane_next_thing -= s_plane_speed;
    if (s_plane_next_thing <= 0) spawn_plane_things();
    collide_plane();
}

void draw_plane(int x, int y, float vy, uint32_t frame) {
    const int nose = (vy < -0.7f) ? -1 : (vy > 0.7f ? 1 : 0);
    const int yy = y + nose;
    const uint16_t outline = rgb(40, 30, 45);
    const uint16_t red = rgb(230, 60, 55);
    const uint16_t red_dark = rgb(160, 35, 40);
    const uint16_t red_light = rgb(255, 130, 110);
    // Tail, fuselage, lower wing and the light cockpit.
    s_gfx->fillTriangle(x, yy + 2, x + 5, yy + 5, x + 1, yy + 9, outline);
    s_gfx->fillTriangle(x + 1, yy + 2, x + 4, yy + 5, x + 2, yy + 8, red);
    s_gfx->fillRect(x + 3, yy + 4, 15, 6, outline);
    s_gfx->fillRoundRect(x + 4, yy + 5, 13, 4, 2, red);  // (x, y, w, h, radius, colour)
    s_gfx->fillTriangle(x + 7, yy + 8, x + 14, yy + 8, x + 11, yy + 12, outline);
    s_gfx->fillTriangle(x + 8, yy + 8, x + 13, yy + 8, x + 11, yy + 10, red_dark);
    s_gfx->drawFastHLine(x + 6, yy + 5, 8, red_light);
    s_gfx->fillRect(x + 10, yy + 3, 4, 3, rgb(120, 210, 255));
    s_gfx->fillRect(x + 7, yy + 7, 7, 2, rgb(245, 245, 250));
    s_gfx->drawFastHLine(x + 7, yy + 9, 7, rgb(180, 185, 200));
    s_gfx->drawPixel(x + 2, yy + 3, red_light);
    const int prop_mid = yy + 7;
    if ((frame / 2) & 1) s_gfx->drawFastVLine(x + 19, prop_mid - 3, 7, rgb(70, 70, 85));
    else s_gfx->drawFastHLine(x + 17, prop_mid, 5, rgb(70, 70, 85));
}

void draw_plane_thing(const Thing &t) {
    const int x = (int)t.x;
    const int y = (int)t.y;
    switch (t.kind) {
        case ThingKind::Balloon:
            s_gfx->fillCircle(x + 5, y + 5, 6, rgb(70, 30, 35));
            s_gfx->fillCircle(x + 5, y + 5, 5, rgb(240, 80, 70));
            s_gfx->fillTriangle(x + 2, y + 8, x + 8, y + 8, x + 5, y + 12, rgb(240, 80, 70));
            s_gfx->drawFastVLine(x + 3, y + 2, 7, rgb(255, 220, 90));
            s_gfx->drawFastVLine(x + 5, y + 1, 9, rgb(255, 250, 240));
            s_gfx->fillRect(x + 4, y + 13, 3, 2, rgb(150, 100, 60));
            break;
        case ThingKind::Bird:
            if ((s_frame / 4) & 1) {
                s_gfx->drawLine(x, y + 4, x + 4, y + 1, rgb(45, 40, 60));
                s_gfx->drawLine(x + 4, y + 1, x + 8, y + 4, rgb(45, 40, 60));
            } else {
                s_gfx->drawLine(x, y + 1, x + 4, y + 4, rgb(45, 40, 60));
                s_gfx->drawLine(x + 4, y + 4, x + 8, y + 1, rgb(45, 40, 60));
            }
            s_gfx->drawPixel(x + 4, y + 5, rgb(240, 180, 60));
            break;
        case ThingKind::Coin: {
            static const int widths[4] = {6, 4, 2, 4};
            const int w = widths[(s_frame / 4) & 3];
            const int cx = x + 3;
            const int r = (w >= 4) ? 3 : 2;
            s_gfx->fillCircle(cx, y + 4, r, rgb(200, 130, 20));
            s_gfx->fillCircle(cx, y + 4, r - 1, rgb(255, 205, 50));
            if (w >= 4) s_gfx->drawFastVLine(cx, y + 2, 4, rgb(255, 245, 170));
            break;
        }
        case ThingKind::Spike: {
            const float wx = s_plane_distance + x;
            const int edge = (int)valley_top(wx);
            const int floor = (int)valley_bottom(wx);
            if (t.from_top) {
                s_gfx->fillTriangle(x, edge, x + t.w / 2, edge + t.h, x + t.w, edge, rgb(104, 58, 65));
                s_gfx->fillTriangle(x + 2, edge, x + t.w / 2, edge + t.h - 2, x + t.w - 2, edge,
                                    rgb(222, 106, 91));
            } else {
                s_gfx->fillTriangle(x, floor, x + t.w / 2, floor - t.h, x + t.w, floor, rgb(104, 58, 65));
                s_gfx->fillTriangle(x + 2, floor, x + t.w / 2, floor - t.h + 2, x + t.w - 2, floor,
                                    rgb(222, 106, 91));
            }
            break;
        }
        default:
            break;
    }
}

void draw_plane_scene() {
    draw_gradient(rgb(120, 170, 235), rgb(215, 235, 250));
    // Storm clouds and forest form the scrolling valley walls.
    for (int x = 0; x < kW; x += 2) {
        const float wx = s_plane_distance + x;
        const int top = (int)valley_top(wx);
        const int bottom = (int)valley_bottom(wx);
        s_gfx->fillRect(x, 0, 2, top, rgb(65, 70, 100));
        s_gfx->fillRect(x, bottom, 2, kH - bottom, rgb(36, 93, 54));
        if (top > 1) s_gfx->drawFastHLine(x, top - 1, 2, rgb(190, 196, 220));
        if (bottom < kH - 1) s_gfx->drawFastHLine(x, bottom, 2, rgb(150, 215, 100));
    }
    for (int x = 4; x < kW; x += 12) {
        const float wx = s_plane_distance + x;
        const int base = (int)valley_base_bottom(wx);
        const int h = tree_height(wx);
        s_gfx->fillTriangle(x - 4, base, x, base - h, x + 4, base, rgb(74, 145, 66));
    }
    for (const Thing &t : s_things) if (t.active) draw_plane_thing(t);
    if (s_scene != Scene::Over) {
        draw_plane(kPlaneX, (int)s_plane_y, s_plane_vy, s_frame);
    }
    for (int i = 0; i < s_spark_count; ++i) {
        const Spark &p = s_sparks[i];
        if (p.life == 0) continue;
        const uint16_t color = (p.life & 2) ? rgb(255, 205, 75) : rgb(245, 88, 55);
        s_gfx->fillCircle((int)p.x, (int)p.y, 1, color);
    }
}

// ---- UI --------------------------------------------------------------------

void draw_dino_icon(int x, int y) {
    draw_dino(x, y, false, false, s_frame);
}

void draw_plane_icon(int x, int y) {
    draw_plane(x, y, -0.8f, s_frame);
}

void draw_menu() {
    draw_gradient(rgb(18, 23, 52), rgb(57, 40, 88));
    draw_centered("GAME ARCADE", 8, kGold);
    draw_centered("TWO ONE-BUTTON GAMES", 31, kMuted, 1);

    const int row_y[2] = {48, 76};
    for (int row = 0; row < 2; ++row) {
        const bool selected = row == s_selected;
        const uint16_t edge = selected ? kGold : rgb(67, 76, 106);
        s_gfx->fillRect(7, row_y[row], 114, 24, selected ? rgb(30, 37, 67) : kPanel);
        s_gfx->drawRect(7, row_y[row], 114, 24, edge);
        if (row == 0) {
            draw_dino_icon(12, row_y[row] + 3);
            draw_text("DINO JUMP", 38, row_y[row] + 4, selected ? kGold : kWhite);
            draw_text("HOLD = HIGHER", 38, row_y[row] + 14, kMuted);
        } else {
            draw_plane_icon(12, row_y[row] + 6);
            draw_text("AIRPLANE", 38, row_y[row] + 4, selected ? kGold : kWhite);
            draw_text("HOLD = CLIMB", 38, row_y[row] + 14, kMuted);
        }
    }
    char scores[32];
    snprintf(scores, sizeof(scores), "HI %04lu  /  %04lu", (unsigned long)s_dino_high,
             (unsigned long)s_plane_high);
    draw_centered(scores, 105, kWhite);
    draw_centered("A:PLAY   B:NEXT", 118, kGold);
}

void draw_hud() {
    s_gfx->fillRect(0, 0, kW, 13, kBlack);
    char left[16], right[16];
    const uint32_t score = (uint32_t)((s_game == Game::Dino) ? s_dino_score : s_plane_score);
    const uint32_t best = (s_game == Game::Dino) ? s_dino_high : s_plane_high;
    snprintf(left, sizeof(left), "HI %04lu", (unsigned long)best);
    snprintf(right, sizeof(right), "%05lu", (unsigned long)score);
    draw_text(left, 3, 2, kMuted);
    draw_text(right, 89, 2, kWhite);
    s_gfx->fillRect(0, 116, kW, 12, kBlack);
    draw_centered((s_game == Game::Dino) ? "A:JUMP  B:PAUSE" : "A:CLIMB  B:PAUSE", 118, kMuted);
}

void draw_overlay() {
    if (s_scene != Scene::Pause && s_scene != Scene::Crash && s_scene != Scene::Over) return;
    const int y = (s_scene == Scene::Over) ? 34 : 43;
    const int h = (s_scene == Scene::Over) ? 68 : 43;
    s_gfx->fillRect(8, y, 112, h, kPanel);
    s_gfx->drawRect(8, y, 112, h, (s_scene == Scene::Crash) ? kRed : kGold);

    if (s_scene == Scene::Pause) {
        draw_centered("PAUSED", y + 9, kWhite, 2);
        draw_centered("A:RESUME  HOLD B", y + 29, kMuted);
    } else if (s_scene == Scene::Crash) {
        draw_centered("CRASH!", y + 12, kRed, 2);
    } else {
        draw_centered("GAME OVER", y + 6, kRed, 2);
        char score[24];
        char bonus[20];
        snprintf(score, sizeof(score), "SCORE %05lu",
                 (unsigned long)((s_game == Game::Dino) ? s_dino_score : s_plane_score));
        snprintf(bonus, sizeof(bonus), (s_game == Game::Dino) ? "EGGS %02u" : "COINS %02u",
                 (unsigned)((s_game == Game::Dino) ? s_dino_eggs : s_plane_coins));
        draw_centered(score, y + 28, kWhite);
        draw_centered(bonus, y + 41, kMuted);
        draw_centered("A:AGAIN  HOLD B", y + 54, kGold);
    }
}

}  // namespace

void begin(Arduino_GFX *target, Arduino_Canvas *canvas) {
    s_gfx = target;
    s_canvas = canvas;
    s_prefs.begin("game", false);
    s_dino_high = s_prefs.getUInt("dino", 0);
    s_plane_high = s_prefs.getUInt("plane", 0);
    randomSeed(esp_random());
}

void input(bool plus_down, bool plus_pressed, bool boot_pressed, bool boot_long, uint32_t now_ms) {
    (void)now_ms;
    s_plus_down = plus_down;

    if (boot_long && s_scene != Scene::Menu) {
        return_to_menu();
        return;
    }

    if (s_scene == Scene::Menu) {
        if (boot_pressed) s_selected = (s_selected + 1) % 2;
        if (plus_pressed) start_game(s_selected == 0 ? Game::Dino : Game::Plane, plus_down);
        return;
    }

    if (boot_pressed) {
        if (s_scene == Scene::Play) s_scene = Scene::Pause;
        else if (s_scene == Scene::Pause) s_scene = Scene::Play;
    }

    if (!plus_pressed) return;
    if (s_scene == Scene::Pause) {
        s_scene = Scene::Play;
    } else if (s_scene == Scene::Over && s_scene_age_ms >= 450) {
        start_game(s_game, plus_down);
    } else if (s_scene == Scene::Play && s_game == Game::Dino) {
        s_dino_jump_buffer = 5;
    }
}

void tick(uint32_t now_ms) {
    (void)now_ms;
    ++s_frame;
    s_scene_age_ms += kFrameMs;

    if (s_scene == Scene::Play) {
        if (s_game == Game::Dino) tick_dino();
        else tick_plane();
    } else if (s_scene == Scene::Crash) {
        for (int i = 0; i < s_spark_count; ++i) {
            Spark &p = s_sparks[i];
            if (p.life == 0) continue;
            p.x += p.vx;
            p.y += p.vy;
            p.vy += 0.12f;
            --p.life;
        }
        if (s_scene_age_ms >= 650) finish_game();
    }
}

void render() {
    if (!s_gfx) return;
    if (s_scene == Scene::Menu) {
        draw_menu();
    } else {
        if (s_game == Game::Dino) draw_dino_scene();
        else draw_plane_scene();
        draw_hud();
        if (s_scene == Scene::Play && s_game == Game::Plane && s_plane_ready) {
            s_gfx->fillRect(27, 44, 74, 28, kPanel);
            s_gfx->drawRect(27, 44, 74, 28, rgb(110, 120, 160));
            draw_centered("HOLD TO CLIMB", 54, kGold);
        }
        draw_overlay();
    }
    if (s_canvas) s_canvas->flush();
}

}  // namespace arcade
