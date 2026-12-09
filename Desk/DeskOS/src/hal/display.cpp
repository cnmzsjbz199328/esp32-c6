#include "display.h"

#include <SPI.h>

#include "board.h"

namespace hal {

namespace {
// Shared bus: one transaction per write, as in SelfTest (O1). Nothing may call
// SPI.end() or create a second SPIClass on FSPI.
Arduino_DataBus *s_bus = new Arduino_HWSPI(DESK_LCD_DC, DESK_LCD_CS, DESK_LCD_SCLK, DESK_LCD_MOSI, DESK_SPI_MISO,
                                           &SPI, true);
Arduino_GFX *s_lcd = new Arduino_ST7735(s_bus, DESK_LCD_RST, 0, true, DESK_LCD_W, DESK_LCD_H, DESK_LCD_COL_OFS,
                                        DESK_LCD_ROW_OFS);
Arduino_Canvas *s_canvas = nullptr;
Arduino_GFX *s_target = nullptr;
bool s_pwm = false;
int s_bl = 100;
uint32_t s_flush_us = 0;
constexpr uint32_t kBlFreq = 5000;
constexpr uint8_t kBlBits = 10;
}  // namespace

bool displayBegin() {
    pinMode(DESK_LCD_CS, OUTPUT);
    digitalWrite(DESK_LCD_CS, HIGH);
    pinMode(DESK_SD_CS, OUTPUT);
    digitalWrite(DESK_SD_CS, HIGH);
    if (!SPI.begin(DESK_LCD_SCLK, DESK_SPI_MISO, DESK_LCD_MOSI)) Serial.println("[BOOT] SPI.begin failed");
    const bool ok = s_lcd->begin(DESK_LCD_SPI_HZ);
    if (!ok) Serial.println("[BOOT] LCD begin failed");
    s_lcd->fillScreen(0);
    s_pwm = ledcAttach(DESK_LCD_BL, kBlFreq, kBlBits);
    if (!s_pwm) {
        pinMode(DESK_LCD_BL, OUTPUT);
        digitalWrite(DESK_LCD_BL, HIGH);
    }
    backlight(100);
    s_canvas = new Arduino_Canvas(DESK_LCD_W, DESK_LCD_H, s_lcd);
    if (s_canvas && s_canvas->begin(GFX_SKIP_OUTPUT_BEGIN)) {
        s_target = s_canvas;
    } else {
        delete s_canvas;
        s_canvas = nullptr;
        s_target = s_lcd;
        Serial.println("[BOOT] canvas allocation failed, drawing directly");
    }
    return ok;
}

Arduino_GFX *gfx() { return s_target; }
bool hasCanvas() { return s_canvas != nullptr; }

void displaySleep(bool asleep) {
    if (asleep) s_lcd->displayOff(); else s_lcd->displayOn();
}

void flush() {
    if (!s_canvas) return;
    const uint32_t t0 = micros();
    s_canvas->flush();
    s_flush_us = micros() - t0;
}

uint32_t lastFlushUs() { return s_flush_us; }

void backlight(int percent) {
    percent = constrain(percent, 0, 100);
    s_bl = percent;
    if (!s_pwm) {
        digitalWrite(DESK_LCD_BL, percent > 0 ? HIGH : LOW);
        return;
    }
    ledcWrite(DESK_LCD_BL, (uint32_t)percent * ((1u << kBlBits) - 1) / 100);
}

int backlightPercent() { return s_bl; }

void screenshot(Print &out) {
    if (!s_canvas) {
        out.println("[SHOT] unavailable (no canvas)");
        return;
    }
    out.printf("[SHOT] %d %d RGB565LE %d\n", DESK_LCD_W, DESK_LCD_H, DESK_LCD_W * DESK_LCD_H * 2);
    out.write((const uint8_t *)s_canvas->getFramebuffer(), DESK_LCD_W * DESK_LCD_H * 2);
    out.print("\n[SHOT] END\n");
}

}  // namespace hal
