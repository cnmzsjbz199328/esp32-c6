# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

## Repository overview

This is Waveshare's official example/support repo for the **ESP32-C6-LCD-0.85** board (ESP32-C6, 0.85" 128×128 ST7735 LCD, Wi-Fi 6 + BT 5 LE, I2S codec, TF card slot, WS2812B RGB LED, two GPIO buttons, battery management). It contains pre-built firmware, Arduino examples, ESP-IDF examples, and hardware schematics — there is no single build for "the repo"; each subfolder under `Example/` is an independent, separately built project.

```
Example/Arduino/examples/<NN_name>/   # one .ino sketch per example
Example/Arduino/libraries/            # bundled third-party libs (see caveat below)
Example/ESP-IDF/<NN_name>/            # one idf.py project per example
firmware/                             # factory image + legacy example .bin files (renamed from Firmware/ upstream)
hardware/                             # schematic PDFs
```

Full docs (pinout, dev-env setup, official flashing walkthrough): https://docs.waveshare.net/ESP32-C6-LCD-0.85 (flashing page: `.../Firmware-Flashing`).

## Board pinout (from `Example/ESP-IDF/01_factory/components/esp_bsp`, cross-checked 2026-12-05 against the schematic's GPIO table)

| Function | Pins |
|---|---|
| LCD SPI (ST7735, SPI2) | MOSI=2, SCLK=1, CS=5, DC=3, RST=4, BL=6 (active HIGH) |
| I2C (both audio chips) | SDA=8, SCL=7; ES8311 @0x18, ES7210 @0x40 |
| SD card | shares the one SPI2 bus with the LCD (MISO=16, MOSI=2, SCLK=1), CS=17 |
| I2S | MCLK=19, BCLK=20, LRCK=22, DOUT=23 (→ES8311 DAC), DIN=21 (←ES7210 mic ADC, TDM); PA_CTRL=15 (NS4150B) |
| WS2812B RGB LED | GPIO 14 (8 LEDs, ring). **Colour order RGB, not GRB** (bench 2026-12-06; the official Arduino example uses `COLOR_ORDER RGB`, the IDF BSP swaps to `(g, r, b)`). With the screen upright, LED 0 is at 9 o'clock and indices go clockwise (V5) |
| Buttons | BOOT btn=GPIO9, PLUS btn=GPIO18; PWR button is a hardware power latch with no GPIO |
| Battery ADC | GPIO0 (charger STAT is not routed to a GPIO) |

Note: the `bsp_display.h` MOSI/SCLK macros are swapped, but they are dead code; the bus is set up from `bsp_spi.h`. GPIO16/17 double as UART0 TX/RX on the exposed pads. The docs' `SD_MMC` example snippet is copied from another board (the C6 has no SDMMC host).

## Flashing (device connection)

The board enumerates over native **USB-Serial/JTAG** (chip: ESP32-C6FH8, 8MB flash). To get a COM port to appear:
1. Hold **BOOT**, plug in (or replug) the USB cable, wait ~1-2s, then release BOOT. This is required if the board isn't already enumerating — it does **not** auto-appear on a plain replug.
2. Once enumerated (`USB Serial Device (COMxx)` in Device Manager on Windows, `/dev/cu.usbmodem*` on macOS), esptool can talk to it directly; a manual BOOT-hold is generally NOT needed for subsequent flashes since USB-Serial/JTAG supports auto-reset into the bootloader.

Flash with esptool (already covers everything the official "Flash Download Tool" GUI does):
```sh
python -m esptool --chip esp32c6 --port COMxx --baud 1152000 write_flash 0x0 <path/to/firmware.bin>
```
- Flash address is always `0x0`.
- For a `merged.bin` produced by `arduino-cli compile` (bootloader+partitions+app combined), flash it the same way at `0x0`.
- Verify a `.bin`'s target chip before flashing: `python -m esptool --chip esp32c6 image_info <file.bin>` and check `Chip ID: 13 (ESP32-C6)`.

**Known issue**: `firmware/examples/02_button_example.bin`, `03_ws2812b_example.bin`, `04_sd_card_test.bin`, and `05_lvgl_example.bin` are tagged `Chip ID: 9 (ESP32-S3)` — upstream's own `firmware/README.md` says they are identical to the ESP32-S3-LCD-0.85 binaries, so they will not run on this ESP32-C6 board. Only `firmware/ESP32-C6-LCD-0.85_FactoryOnly_20260507.bin` has the C6 chip ID (`Chip ID: 13`); it is a byte-identical rename of the old `Firmware/01_factory.bin` (upstream `b73e562`, merged 2026-12-06). Don't trust the pre-built `.bin` files blindly; check `image-info` first, or build from the matching `Example/` source instead.

## Building the Arduino examples

Toolchain: `arduino-cli` with the `esp32:esp32` core installed (`arduino-cli core install esp32:esp32`).

Board FQBN and options (from `Example/Arduino/ESP32-C6-LCD-0.85-Arduino-Setting.png`):
```
esp32:esp32:esp32c6:CDCOnBoot=cdc,FlashSize=8M,PartitionScheme=default_8MB
```
(`USB CDC On Boot: Enabled`, `Flash Size: 8MB`, `Partition Scheme: 8M with spiffs (3MB APP/1.5MB SPIFFS)`, `Upload Speed: 921600`.)

Compile:
```sh
arduino-cli compile --fqbn esp32:esp32:esp32c6:CDCOnBoot=cdc,FlashSize=8M,PartitionScheme=default_8MB \
  Example/Arduino/examples/<NN_name> --output-dir <build_dir>
```
Then flash `<build_dir>/<sketch>.ino.merged.bin` at `0x0` as above (or use `arduino-cli upload` directly if the COM port is stable).

**Library caveat**: `Example/Arduino/libraries/GFX_Library_for_Arduino` bundled in this repo is v1.6.0, which does **not** compile against esp32 core 3.3.11 (`spiFrequencyToClockDiv` signature mismatch in `Arduino_ESP32SPIDMA.cpp`). Install the current version from the Library Manager instead and don't pass `--library` pointing at the bundled copy:
```sh
arduino-cli lib install "GFX Library for Arduino"
```
Other bundled libraries (`FastLED`, `OneButton`, `U8g2`, `lvgl`, `ESP32-audioI2S-master`, `esp32-waveshare-epd`) haven't been verified against the current core and may have the same kind of drift — check compile errors for signature mismatches before assuming the code is wrong.

## Building the ESP-IDF examples

Each `Example/ESP-IDF/<NN_name>/` is a standalone idf.py project (the official docs require ESP-IDF >= 5.5.0, set up via `idf.py set-target esp32c6` once per project). Standard flow:
```sh
cd Example/ESP-IDF/<NN_name>
idf.py set-target esp32c6
idf.py build
idf.py -p COMxx flash monitor
```
Dependencies are pulled via the IDF Component Manager — see each project's `main/idf_component.yml` (e.g. `01_factory` pulls `lvgl/lvgl`, `espressif/esp_lvgl_port`, `espressif/esp_codec_dev`, `espressif/button`, `espressif/led_strip`, `teriyakigod/esp_lcd_st7735`).

## Our own SelfTest sketch (not part of the official repo)

`SelfTest/` is a bring-up test we added ourselves, modeled on the test-design conventions (PASS/WARN/FAIL reporting, I2C scan, button idle-state check, LED sweep, SD mount attempt) used by the ESP32-S3-LCD-0.85 BSP in the sibling `esp32_test` repo — hardware details are NOT shared between the two boards, only the methodology. `SelfTest/pins.h` carries the same `[OK]`/`[REF]`/`[DOC]` confidence tagging as that reference project. See `SelfTest/README.md` for the current verification snapshot (6 PASS / 1 WARN / 0 FAIL as of 2026-12-06) and open items (notably: battery ADC has no calibrated mV ratio yet, and a 2026-12-05 finding that `test_sdcard()`'s local `SPIClass` detached the shared SPI2 pins when it went out of scope, likely leaving the LCD dead for later tests; that was fixed in code the same day with the user's explicit approval: `spi_bus_begin()` brings up one bus, and the LCD and SD share the global `SPI`. Bench check V3 confirmed the fix on real hardware on 2026-12-06 (E2). Never add a second `SPIClass` on FSPI or call `SPI.end()`. The `0x40` I2C device is resolved as the ES7210 mic ADC). The SelfTest UI language is English (user decision 2026-12-05). The SD-card SPI pins in the official `bsp_spi.h` were initially suspected of a swap vs. `bsp_display.h` but are bench-confirmed correct as-declared, and 400kHz (not the Arduino SD library's 4MHz default) is the working init frequency — but SD *mount reliability* itself is unresolved flaky (worked once, failed on repeated later attempts across both soft reset and full power-cycle) and reported as WARN, not FAIL. **Do not spend time re-debugging the SD interface unless the user explicitly asks** — this is a deliberate instruction, not an oversight.

Pending bench checks and optimizations (waiting on hardware) are listed in `SelfTest/docs/01_PENDING_BENCH_CHECKS.md`. The graphical-UI plan (E0, design only: an 8-segment status ring that mirrors the 8-LED ring) is `SelfTest/docs/02_UI_REDESIGN_PLAN.md`. P0 (bench checks V1–V9) was completed on real hardware on 2026-12-06 and P1 (graphical framework: `st_model`, `input`, `hw_tests`, `ui_render`, `led_mirror`, `ui_theme.h`, generated `ui_icons.h`) is implemented and bench-accepted; testing is described in `SelfTest/docs/03_TESTING.md` (host tests: `bash SelfTest/test/run_host_tests.sh`; device smoke test: serial `t`). Later UI work takes its methods (not its hardware details) from https://github.com/Waveshare-wulu/desk-buddy, at the user's request. P3 (audio) was skipped by the user's decision.

`01_factory` is the most complete example and shows the overall architecture other examples follow: a `components/esp_bsp/` BSP layer (`bsp_display`, `bsp_i2c`, `bsp_spi`, `bsp_codec`, `bsp_sdcard`, `bsp_wifi`, `bsp_led`, `bsp_power_manager`) that owns pin config and peripheral init, plus a `components/lvgl_ui/` layer with a tileview-based UI driven by the two buttons (BOOT = next tile, PLUS = prev tile / long-press toggles the WS2812 effect). `app_main` in `main/main.c` wires these together and starts an ES8311 record/playback task triggered by long-pressing BOOT.
