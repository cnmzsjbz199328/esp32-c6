// ESP32-C6-LCD-0.85 wiring used by DeskOS. Values and confidence tags come
// from SelfTest/pins.h (bench-verified 2026-12-06); only what DeskOS uses is
// repeated here so the product does not depend on the diagnostic sketch.
#pragma once

// LCD (ST7735 128x128) on the one SPI2 bus, shared with the SD card.
#define DESK_LCD_MOSI 2   // [OK]
#define DESK_LCD_SCLK 1   // [OK]
#define DESK_SPI_MISO 16  // [OK] only the SD card drives it; the bus starts with it
#define DESK_LCD_DC 3     // [OK]
#define DESK_LCD_RST 4    // [OK]
#define DESK_LCD_CS 5     // [OK]
#define DESK_LCD_BL 6     // [OK] active HIGH, LEDC 5 kHz / 10 bit (V6)
#define DESK_SD_CS 17     // [REF] held HIGH so the card never answers LCD traffic
#define DESK_LCD_W 128
#define DESK_LCD_H 128
#define DESK_LCD_COL_OFS 2  // [OK] V4
#define DESK_LCD_ROW_OFS 3  // [OK] V4
#define DESK_LCD_SPI_HZ 40000000  // [OK] V7: 9.16 ms per full frame

// WS2812B ring. GPIO8 is I2C SDA on this board: never use LED_BUILTIN/RGB_BUILTIN.
#define DESK_LED_PIN 14    // [REF]
#define DESK_LED_COUNT 8   // [REF]
#define DESK_LED_ORDER RGB // [OK] P2 bench: the ring is RGB, not GRB
// [OK] V5: screen upright, LED 0 at 9 o'clock, clockwise. UI slot k (0 = 12
// o'clock, clockwise) is LED (k + 2) % 8.
#define DESK_LED_FOR_SLOT(k) (((k) + 2) % 8)

// Buttons, active LOW with external 10k pull-ups.
#define DESK_BTN_BOOT 9   // [OK] "B"; strapping pin: never a boot-time gesture
#define DESK_BTN_PLUS 18  // [OK] "A"

#define DESK_BAT_ADC 0    // [REF] raw ADC only, no mV conversion (not calibrated)
