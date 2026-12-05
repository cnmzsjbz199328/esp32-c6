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
//
// 2026-12-05 cross-check: every pin below was compared against the GPIO table
// on the official schematic (hardware/schematics/ESP32-C6-LCD-0.85-Schematics.pdf)
// and against docs.waveshare.com/ESP32-C6-LCD-0.85. All of them match.

#pragma once

// The core variant's pins_arduino.h must come first so the overrides below
// (PIN_RGB_LED) win regardless of the including file's include order.
#include <Arduino.h>

// ============================================================================
// LCD -- ST7735, 128x128, 4-wire SPI on the SHARED SPI2 bus (see "Shared
// SPI2 bus" below the SD section; the SD card is the other device on it)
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
// I2C -- control bus for BOTH audio chips (ES8311 DAC + ES7210 mic ADC)
// ============================================================================
// Schematic: the same GPIO7/8 pair is also routed to the exposed SCL/SDA pads
// and to an "IMU" block (4.7k pull-ups R14/R19) -- no IMU chip is fitted on
// this board (official docs list none, and the bench scan sees only 0x18/0x40).
#define PIN_I2C_SDA    8   // [REF] Example/ESP-IDF/.../bsp_i2c.h, schematic GPIO table
#define PIN_I2C_SCL    7   // [REF]
#define I2C_FREQ       400000
#define ES8311_ADDR    0x18 // [OK] bench scan 2026-08-24; ES8311 default address
#define ES7210_ADDR    0x40 // [OK] bench scan 2026-08-24; schematic U6 (A0/A1 straps R33/R34 NC -> 0x40)

// ============================================================================
// Audio -- I2S data path (NOT exercised by SelfTest, documented for completeness)
// ============================================================================
// Playback: ESP DOUT -> ES8311 DSDIN -> NS4150B class-D amp -> speaker header.
// Record:   2 mics -> ES7210 (MIC1/MIC2, with ES8311 output looped into MIC3
//           as the AEC echo reference) -> ES7210 SDOUT1 -> ESP DIN, TDM 4-slot.
// The ES8311's own ADC output is NOT routed to the ESP; the ES7210 is the
// only capture path. Official 01_factory bsp_codec.c configures it this way.
#define PIN_I2S_MCLK   19  // [REF] bsp_codec.c + schematic GPIO table
#define PIN_I2S_BCLK   20  // [REF] schematic net I2S_SCLK
#define PIN_I2S_LRCK   22  // [REF]
#define PIN_I2S_DOUT   23  // [REF] schematic net I2S_DSDIN (ESP -> ES8311)
#define PIN_I2S_DIN    21  // [REF] schematic net I2S_ASDOUT (ES7210 -> ESP)
#define PIN_PA_CTRL    15  // [REF] NS4150B CTRL, active HIGH; 10k pull-down R50 keeps amp off at reset

// ============================================================================
// SD card -- SPI, SHARING the LCD's bus
// ============================================================================
// The ESP32-C6 has only ONE general-purpose SPI controller (SPI2/FSPI), so the
// LCD and SD card share it: SCLK=GPIO1 and MOSI=GPIO2 for both, MISO=GPIO16
// used only by the SD card, separate CS lines (LCD=5, SD=17). Schematic GPIO
// table confirms this. The official ESP-IDF BSP initializes the bus ONCE
// (bsp_spi.c) and attaches LCD + SD as two devices on it. (bsp_display.h
// declares MOSI=1/SCLK=2, swapped, but those macros are dead code -- the bus
// is set up from bsp_spi.h's correct values.)
//
// History: an earlier version of this comment thought the SD pins were
// "swapped" relative to the LCD. That was really PIN_LCD_MOSI/SCLK being
// transposed in this file (fixed 2026-08-25); the SD pins were always right.
//
// GPIO16/17 ALSO double as UART0 TX/RX (schematic nets ESP_TXD/ESP_RXD, broken
// out on the exposed UART pads). Anything wired to those pads conflicts with
// the SD card; the ROM bootloader also prints its boot log on GPIO16.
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
// Shared SPI2 bus (LCD + SD) -- brought up ONCE, owned by the global `SPI`
// ============================================================================
// Since 2026-12-05 (user-approved fix O1, see docs/01_PENDING_BENCH_CHECKS.md)
// SelfTest.ino starts the bus once with these three pins, and both the LCD
// driver and SD.begin() use the global `SPI` object. Never create a second
// SPIClass on FSPI or call SPI.end(): that detaches GPIO1/2/16 and the LCD
// stops updating.
#define PIN_SPI_SCLK   PIN_LCD_SCLK
#define PIN_SPI_MOSI   PIN_LCD_MOSI
#define PIN_SPI_MISO   PIN_SD_MISO   // only the SD card drives it
static_assert(PIN_SD_SCLK == PIN_LCD_SCLK && PIN_SD_MOSI == PIN_LCD_MOSI,
              "LCD and SD share one SPI2 bus: SCLK/MOSI must be the same pins");

// ============================================================================
// WS2812B RGB LED strip
// ============================================================================
// The generic esp32c6 Arduino variant (core 3.3.11 pins_arduino.h) defines
// PIN_RGB_LED 8 for the Espressif DevKit's LED, and LED_BUILTIN / RGB_BUILTIN
// from it. On THIS board GPIO8 is I2C SDA: never use LED_BUILTIN, RGB_BUILTIN
// or rgbLedWrite() here. Undefine first so 14 wins without a redefinition
// warning, whatever the include order.
#ifdef PIN_RGB_LED
#undef PIN_RGB_LED
#endif
#define PIN_RGB_LED    14  // [REF]
#define RGB_LED_COUNT  8   // [REF] Example/ESP-IDF/.../bsp_led.h WS2812_LED_COUNT
// [OK] bench 2026-12-06: the ring's colour order is RGB, not the WS2812B
// default GRB (with GRB, red showed green and green showed magenta-red).
// Matches Example/Arduino/examples/03_ws2812b_example (COLOR_ORDER RGB) and
// the official BSP's led_strip_set_pixel(strip, i, g, r, b) swap.
#define RGB_LED_ORDER  RGB
// [OK] bench 2026-12-06 (V5): with the screen upright, LED 0 sits at
// 9 o'clock and the index grows clockwise, 45 deg apart.

// ============================================================================
// Buttons (BOOT + PLUS), both active LOW, need INPUT_PULLUP
// ============================================================================
#define PIN_BTN_BOOT   9   // [OK] bench idle-state test 2026-08-24; schematic K1 + external 10k pull-up R8
#define PIN_BTN_PLUS   18  // [OK] bench idle-state test 2026-08-24; schematic Key1 + external 10k pull-up R7
// The third button, PWR, has NO GPIO: it drives a hardware push-button
// power controller (schematic U2 ECJ23001 -> P-FET Q5 gating VSYS). Long
// press cuts power on battery, short press powers on. Not testable from
// firmware. There is no RESET button -- CHIP_EN is just an RC (R9/C16).

// ============================================================================
// Battery ADC -- ratio NOT bench-calibrated, treat readings as informational only
// ============================================================================
#define PIN_BAT_ADC    0   // [REF] Example/ESP-IDF/.../bsp_power_manager.c bat_adc_pin_
// No charging-status GPIO and no separate battery-power-enable GPIO are
// wired on this board per the official BSP (both left as GPIO_NUM_NC there).
// Schematic agrees: the ETA6098 charger's STAT output (net CHG_STAT) only
// goes to a test pad, not to any GPIO.

// ============================================================================
// Pins with special functions at reset (ESP32-C6) -- don't repurpose casually
// ============================================================================
// Strapping: GPIO4 (MTMS) = LCD_RST, GPIO5 (MTDI) = LCD_CS, GPIO8 = I2C SDA
// (its 4.7k pull-up keeps it HIGH, which download mode requires), GPIO9 = BOOT,
// GPIO15 = PA_CTRL (pulled down). The board's wiring keeps all of them at
// safe levels during reset.
// GPIO12/13 = native USB D-/D+ (USB-Serial/JTAG, the only flashing/console
// path -- there is no USB-UART bridge). GPIO0/1 are the 32k-crystal pins but
// no 32k crystal is fitted, so they're free as BAT_ADC/SPI SCLK.
// No PSRAM on the ESP32-C6FH8; 8MB flash is in-package.
