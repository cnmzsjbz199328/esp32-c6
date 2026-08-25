// pins.h -- ESP32-C6-LCD-0.85 pin/parameter reference table for SelfTest.
//
// This is NOT part of Waveshare's official Example/ tree -- it's our own
// board-bring-up test, modeled on the selftest design pattern used by the
// ESP32-S3-LCD-0.85 BSP in ../../esp32_test/boards/lcd_085/bsp_pins.h
// (status tags, PASS/WARN/FAIL selftest reporting). Hardware details
// (pin numbers, LCD driver chip, SD interface) are NOT shared between the
// S3 and C6 boards -- only the test methodology is reused.
//
// Status tags (same convention as the S3 BSP repo):
//   [OK]   bench-verified on this exact board during this session
//   [REF]  taken from Waveshare's official ESP-IDF example source
//          (Example/ESP-IDF/01_factory/components/esp_bsp/*), not yet
//          independently bench-verified by us
//   [DOC]  best guess / no direct source, lowest confidence

#pragma once

// ============================================================================
// LCD -- ST7735, 128x128, 4-wire SPI (dedicated bus, not shared with SD)
// ============================================================================
// CORRECTED 2026-08-25: PIN_LCD_MOSI/PIN_LCD_SCLK were transposed below (swap
// bug, not a naming quirk). 04_gfx_helloworld.ino line 6 constructs
// Arduino_HWSPI(dc, cs, sck, mosi, miso) = (3, 5, 1, 2, GFX_NOT_DEFINED), i.e.
// the real working wiring is SCK=1, MOSI=2. Caught cross-checking against the
// sibling esp32-c6-hub project, which bench-confirmed the correct wiring via
// actual visual pixel rendering (not just an object-property check) and had
// already fixed its own copy of this file.
#define PIN_LCD_MOSI   2   // [OK] verified: Example/Arduino/examples/04_gfx_helloworld ran correctly
#define PIN_LCD_SCLK   1   // [OK] verified: Example/Arduino/examples/04_gfx_helloworld ran correctly
#define PIN_LCD_MISO   -1  // [REF] not connected (write-only display)
#define PIN_LCD_DC     3   // [OK]
#define PIN_LCD_RST    4   // [OK]
#define PIN_LCD_CS     5   // [OK]
#define PIN_LCD_BL     6   // [OK] active HIGH
#define LCD_W          128
#define LCD_H          128
// Arduino_ST7735 constructor args used successfully in 04_gfx_helloworld:
// rotation=0, IPS=true, col offset=2, row offset=3.

// ============================================================================
// I2C -- ES8311 audio codec control bus
// ============================================================================
#define PIN_I2C_SDA    8   // [REF] Example/ESP-IDF/.../bsp_i2c.h
#define PIN_I2C_SCL    7   // [REF]
#define I2C_FREQ       400000
#define ES8311_ADDR    0x18 // [REF] ES8311 default I2C address (also matches the S3 board)

// ============================================================================
// SD card -- SPI
// ============================================================================
// GPIO1/GPIO2 here are the same two pins the LCD uses as SCLK/MOSI, with the
// roles swapped -- we initially suspected this was a vendor copy-paste bug
// (like the wrong chip ID we found in Firmware/*.bin) and that the real
// wiring shared the LCD's bus. BENCH-DISPROVEN 2026-08-24: with a real card
// inserted, test_sdcard()'s pin/frequency sweep mounted successfully with
// these exact pins AS DECLARED. The swap theory was wrong.
#define PIN_SD_MISO    16  // [OK] bench-verified 2026-08-24, 32GB card mounted (see flakiness note below)
#define PIN_SD_MOSI    2   // [OK] bench-verified 2026-08-24
#define PIN_SD_SCLK    1   // [OK] bench-verified 2026-08-24
// The actual root cause of the earlier mount failure: SD.begin() with the
// Arduino SD library's default 4MHz init frequency failed on this card; the
// SD-spec-mandated safe init speed of 400kHz mounted it once. Some cards
// need the slow init handshake -- if a mount ever fails on this board again,
// try 400kHz before suspecting the pins.
#define PIN_SD_INIT_FREQ_HZ 400000  // [OK] bench-verified 2026-08-24; 4MHz failed on this card
//
// UNRESOLVED: mount reliability itself, not pins/frequency. It mounted once
// with the settings above, then failed repeatedly on later attempts
// (soft reset and full USB power-cycle, 5 retries each). Reported as WARN
// in SelfTest.ino, not FAIL. Per user instruction (2026-08-24): do not
// spend more time debugging this interface unless explicitly asked again --
// further diagnosis needs hands-on hardware checks (different card, PC
// card reader), not more code iteration.
#define PIN_SD_CS      17  // [REF] Example/ESP-IDF/.../bsp_sdcard.h (CS is unambiguous, only one candidate)

// ============================================================================
// WS2812B RGB LED strip
// ============================================================================
#define PIN_RGB_LED    14  // [REF]
#define RGB_LED_COUNT  8   // [REF] Example/ESP-IDF/.../bsp_led.h WS2812_LED_COUNT

// ============================================================================
// Buttons (BOOT + PLUS), both active LOW, need INPUT_PULLUP
// ============================================================================
#define PIN_BTN_BOOT   9   // [REF]
#define PIN_BTN_PLUS   18  // [REF]

// ============================================================================
// Battery ADC -- ratio NOT bench-calibrated, treat readings as informational only
// ============================================================================
#define PIN_BAT_ADC    0   // [REF] Example/ESP-IDF/.../bsp_power_manager.c bat_adc_pin_
// No charging-status GPIO and no separate battery-power-enable GPIO are
// wired on this board per the official BSP (both left as GPIO_NUM_NC there).
