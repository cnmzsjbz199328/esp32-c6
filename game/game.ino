// Standalone game app for the Waveshare ESP32-C6-LCD-0.85.
// PLUS is the single gameplay button; BOOT selects, pauses, and returns.

#include <Arduino.h>
#include <Arduino_GFX_Library.h>
#include <SPI.h>

#include "arcade.h"
#include "board.h"

static constexpr uint32_t kLcdSpiHz = 40000000;
static Arduino_DataBus *lcd_bus =
    new Arduino_HWSPI(GAME_LCD_DC, GAME_LCD_CS, GAME_LCD_SCLK, GAME_LCD_MOSI, GFX_NOT_DEFINED, &SPI, true);
static Arduino_GFX *lcd =
    new Arduino_ST7735(lcd_bus, GAME_LCD_RST, 0, true, GAME_LCD_W, GAME_LCD_H, 2, 3);
static Arduino_Canvas *canvas = nullptr;

// Same semantics as C6 Desk: BOOT acts on release (click) or after 1 s (long),
// and a long press never produces a click first.
constexpr uint32_t kLongMs = 1000;

struct Button {
    bool initialized = false;
    bool raw = false;
    bool stable = false;
    bool pressed_edge = false;
    bool click_edge = false;   // released before the long-press time (no long sent)
    bool long_edge = false;
    bool long_sent = false;
    uint32_t raw_changed_ms = 0;
    uint32_t down_ms = 0;

    void begin(bool down, uint32_t now_ms) {
        initialized = true;
        raw = stable = down;
        raw_changed_ms = down_ms = now_ms;
        long_sent = down;
    }

    void update(bool down, uint32_t now_ms) {
        pressed_edge = false;
        click_edge = false;
        long_edge = false;
        if (!initialized) {
            begin(down, now_ms);
            return;
        }
        if (down != raw) {
            raw = down;
            raw_changed_ms = now_ms;
        }
        if (raw != stable && now_ms - raw_changed_ms >= 25) {
            stable = raw;
            if (stable) {
                pressed_edge = true;
                down_ms = raw_changed_ms;
                long_sent = false;
            } else {
                if (!long_sent) click_edge = true;
                long_sent = false;
            }
        }
        if (stable && !long_sent && now_ms - down_ms >= kLongMs) {
            long_sent = true;
            long_edge = true;
        }
    }
};

static Button boot_button;
static Button plus_button;
static uint32_t last_frame_ms = 0;
static bool lcd_ready = false;

static void init_backlight() {
    if (ledcAttach(GAME_LCD_BL, 5000, 10)) {
        ledcWrite(GAME_LCD_BL, 1023);
    } else {
        pinMode(GAME_LCD_BL, OUTPUT);
        digitalWrite(GAME_LCD_BL, HIGH);
    }
}

void setup() {
    Serial.begin(115200);

    pinMode(GAME_LCD_CS, OUTPUT);
    digitalWrite(GAME_LCD_CS, HIGH);
    pinMode(GAME_SD_CS, OUTPUT);
    digitalWrite(GAME_SD_CS, HIGH);
    pinMode(GAME_BTN_BOOT, INPUT_PULLUP);
    pinMode(GAME_BTN_PLUS, INPUT_PULLUP);

    // Use the board's one SPI2 bus and its known-good 40 MHz LCD setting.
    SPI.begin(GAME_LCD_SCLK, GAME_LCD_MISO, GAME_LCD_MOSI);
    lcd_ready = lcd->begin(kLcdSpiHz);
    init_backlight();
    lcd->fillScreen(RGB565_BLACK);

    canvas = new Arduino_Canvas(GAME_LCD_W, GAME_LCD_H, lcd);
    Arduino_GFX *draw_target = lcd;
    if (canvas && canvas->begin(GFX_SKIP_OUTPUT_BEGIN)) {
        draw_target = canvas;
    } else {
        delete canvas;
        canvas = nullptr;
        Serial.println("[game] canvas allocation failed; using direct LCD drawing");
    }

    arcade::begin(draw_target, canvas);
    if (!lcd_ready) Serial.println("[game] LCD init failed");

    const uint32_t now = millis();
    boot_button.begin(digitalRead(GAME_BTN_BOOT) == LOW, now);
    plus_button.begin(digitalRead(GAME_BTN_PLUS) == LOW, now);
    arcade::render();
    last_frame_ms = now;
}

void loop() {
    const uint32_t now = millis();
    boot_button.update(digitalRead(GAME_BTN_BOOT) == LOW, now);
    plus_button.update(digitalRead(GAME_BTN_PLUS) == LOW, now);

    arcade::input(plus_button.stable, plus_button.pressed_edge, boot_button.click_edge,
                  boot_button.long_edge, now);

    // Fixed 33 ms game steps that follow real time: catch up a few steps after a
    // slow frame instead of slowing the game, and resynchronise after long stalls.
    int steps = 0;
    while (now - last_frame_ms >= 33 && steps < 4) {
        last_frame_ms += 33;
        arcade::tick(now);
        ++steps;
    }
    if (now - last_frame_ms >= 33) last_frame_ms = now;
    if (steps) arcade::render();
    delay(1);
}
