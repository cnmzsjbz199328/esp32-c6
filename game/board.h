#pragma once

// ESP32-C6-LCD-0.85 board wiring, cross-checked against SelfTest/pins.h.
constexpr int GAME_LCD_W = 128;
constexpr int GAME_LCD_H = 128;
constexpr int GAME_LCD_MOSI = 2;
constexpr int GAME_LCD_SCLK = 1;
constexpr int GAME_LCD_MISO = 16;  // the LCD does not use MISO; shared SPI2 pin
constexpr int GAME_LCD_DC = 3;
constexpr int GAME_LCD_RST = 4;
constexpr int GAME_LCD_CS = 5;
constexpr int GAME_LCD_BL = 6;
constexpr int GAME_BTN_BOOT = 9;
constexpr int GAME_BTN_PLUS = 18;
constexpr int GAME_SD_CS = 17;
