# SelfTest

Basic hardware bring-up test for this specific Waveshare ESP32-C6-LCD-0.85 board. Not part of Waveshare's official `Example/` tree — our own addition, modeled on the selftest design used by the ESP32-S3-LCD-0.85 BSP (`../../esp32_test/boards/lcd_085/selftest.cpp`): PASS/WARN/FAIL reporting, I2C bus scan, button idle-state check, LED sweep, SD mount attempt, plus a Wi-Fi scan (radio check). Only the *test methodology* is borrowed — pin numbers and peripherals are this board's own (see `pins.h`).

## Build & flash

```sh
arduino-cli compile --fqbn esp32:esp32:esp32c6:CDCOnBoot=cdc,FlashSize=8M,PartitionScheme=default_8MB \
  SelfTest --output-dir <build_dir>
python -m esptool --chip esp32c6 --port COMxx --baud 1152000 write_flash 0x0 <build_dir>/SelfTest.ino.merged.bin
```

`COMxx` is the Windows name; on macOS the port is `/dev/cu.usbmodem*`. On macOS, `tools/setup_toolchain.sh` installs the pinned toolchain once and `tools/bench_baseline.sh` does compile → Chip ID check → flash → time-limited serial capture in one go (see `docs/01_PENDING_BENCH_CHECKS.md` §1).

Requires the Library Manager versions of `GFX Library for Arduino` and `FastLED` (not the ones bundled under `Example/Arduino/libraries/` — see `../CLAUDE.md`).

Results print over serial (115200 baud) on boot and also paint a PASS/WARN/FAIL list on the LCD. `loop()` then just logs BOOT/PLUS button press/release edges to serial, for a live continuity check.

## Verification snapshot (2026-08-24, this board)

| Test | Result | Notes |
|---|---|---|
| LCD (ST7735, 128×128) | PASS | Ran with `PIN_LCD_MOSI`/`PIN_LCD_SCLK` transposed in `pins.h` (fixed 2026-08-25 to MOSI=2/SCLK=1, matching `04_gfx_helloworld.ino`'s `Arduino_HWSPI(dc, cs, sck, mosi, miso)` call and cross-confirmed against the sibling `esp32-c6-hub` project's visual pixel test) — see caveat below on what this PASS actually checked |
| Backlight (GPIO6) | PASS | Visual only |
| I2C scan | PASS | Found `0x18` (ES8311) **and `0x40`**. From the schematic (`hardware/schematics/ESP32-C6-LCD-0.85-Schematics.pdf`, "Codec" sheet), `U6` is an **ES7210** 4-channel mic ADC. Its address straps R33/R34 are not fitted, which gives the default address `0x40`. *Correction 2026-12-05:* an earlier version of this row said the official firmware doesn't use the ES7210. That was wrong. `01_factory/components/esp_bsp/bsp_codec.c` sets it up as the input codec (TDM, 4 slots), and it is the only mic path on the board. Since 2026-12-05 the test expects both chips and reports WARN if either one is missing. |
| Buttons idle state (BOOT=GPIO9, PLUS=GPIO18) | PASS | Both read HIGH at rest as expected |
| SD card mount | WARN (flaky) | Pins/frequency are correct: mounted successfully once (correct `bsp_spi.h` pins as-declared, 400kHz init speed, 32GB card, 29818 MB). But it then failed repeatedly on later attempts — a soft reset, and a full USB unplug/replug power cycle, each retried 5x — with no root cause pinned down. **Not pursued further per user instruction; don't spend time re-debugging this interface unless explicitly asked.** If it comes up again: try the card in a PC reader (confirm FAT32, not exFAT) or try a different card before suspecting code/pins again — those are already bench-confirmed correct. |
| Battery ADC (GPIO0) | INFO only | Raw ADC ~1403-1405 (12-bit). No bench-calibrated mV conversion ratio exists yet for this board (the S3 board's `×3.0` ratio is not known to apply here) — treat as a relative/liveness signal only, not a real voltage. **Deliberately not being pursued — see open items.** |
| WS2812B LED ×8 (GPIO14) | PASS | Sweep + RGB flood ran without error; color/order needs eyeballing against the physical board (FastLED reported using its `PARLIO` driver backend on this chip) |

| Wi-Fi scan | PASS (2026-12-06) | Added 2026-12-05; bench-run 2026-12-06: `4 networks, best -51 dBm`. It runs one 2.4 GHz scan to prove the RF front end and chip antenna work; Wi-Fi 6, BLE 5 and 802.15.4 all share them. Result: FAIL on a scan error, WARN on 0 networks, PASS otherwise. |

**Summary: 5 PASS, 1 WARN (SD, flaky), 0 FAIL** (the 2026-08-24 run, before the Wi-Fi test existed).

**2026-12-06 re-run (after O1, core 3.3.11, macOS host): 6 PASS, 1 WARN (SD), 0 FAIL.** I2C `18 40 (ES8311+ES7210 ok)`, Wi-Fi `4 networks, best -51 dBm`, all eight rows plus the summary line visible on the LCD (V3). Full bench results for V1–V9 (LCD offsets, LED ring orientation, backlight PWM, flush timing, heap) are in [`docs/01_PENDING_BENCH_CHECKS.md`](docs/01_PENDING_BENCH_CHECKS.md) §2/§5; raw serial logs are under `logs/`.

## Cross-check against the official docs and schematic (2026-12-05)

Sources: [docs.waveshare.com/ESP32-C6-LCD-0.85](https://docs.waveshare.com/ESP32-C6-LCD-0.85) (main page plus the Resources, Arduino, ESP-IDF and Firmware-Flashing pages), the GPIO table on the official schematic, and `Example/ESP-IDF/01_factory/components/esp_bsp/`. The docs page shows its GPIO table only as an image, so the schematic's GPIO table was the authoritative source.

**Every pin in `pins.h` matches the schematic.** Coverage of each hardware block:

| Hardware block | GPIO / chip | Covered by SelfTest? |
|---|---|---|
| ST7735 0.85" 128×128 IPS LCD (offsets 2/3) | SPI2: SCLK 1, MOSI 2, DC 3, RST 4, CS 5 | Yes, but the test is weak (see open items) |
| Backlight (N-FET Q1, active HIGH) | 6 | Yes (visual) |
| ES8311 DAC | I2C 0x18 on SDA 8 / SCL 7 | I2C ACK only |
| ES7210 mic ADC, 2 mics + AEC loopback | I2C 0x40 | I2C ACK only |
| I2S data path | MCLK 19, BCLK 20, LRCK 22, DOUT 23, DIN 21 | **No.** Defined in `pins.h`; use `01_factory` for an audio test |
| NS4150B speaker amp | PA_CTRL 15 (pulled down) | **No** (same as above) |
| microSD (SPI, shares the LCD's bus) | MISO 16, CS 17 | Yes (WARN, flaky) |
| 8 × WS2812B ring | 14 | Yes (visual) |
| BOOT / PLUS buttons (external 10k pull-ups) | 9 / 18 | Yes |
| PWR button | none: hardware power latch (U2 + Q5) | Can't be tested from firmware |
| Battery ADC | 0 | INFO only (raw value) |
| ETA6098 charger STAT | not routed to a GPIO (test pad only) | n/a |
| Native USB-Serial/JTAG | 12 / 13 | Implicitly (serial output works) |
| Wi-Fi 6 / BLE 5 / 802.15.4 radio | internal | Yes, since 2026-12-05 (Wi-Fi scan) |
| IMU footprint (shares I2C 7/8) | none fitted | n/a (the scan confirms nothing else is on the bus) |

Other points from the cross-check:

- **Mistakes in the official docs.** The docs' Arduino `07_sd_card_test` snippet uses `SD_MMC` 4-bit on pins 16/15/17/18/13/14. That snippet comes from a different board: the ESP32-C6 has no SDMMC host, and those pins clash with PA_CTRL, PLUS, USB and the LED. The `.ino` actually in this repo uses SPI on 1/16/2/17, as does `SelfTest`. Some of the docs' factory-demo text and image names also come from the ESP32-S3-LCD-0.85.
- **Upstream firmware.** Upstream commit `b73e562` (merged into this repo on 2026-12-06, O4) renamed `Firmware/` to `firmware/`. The factory image `firmware/ESP32-C6-LCD-0.85_FactoryOnly_20260507.bin` is a byte-identical rename of the old `Firmware/01_factory.bin` (git `R100`, `Chip ID: 13`), not a new build. The old example `.bin`s moved to `firmware/examples/`; upstream's `firmware/README.md` confirms they are byte-identical to the S3 board's binaries (`Chip ID: 9`), which matches the chip-ID problem described in `../CLAUDE.md`.
- **Toolchain versions in the docs.** Arduino core 3.2.0 with GFX Library 1.6.0 (the bundled copy), and ESP-IDF **≥ 5.5.0**. `SelfTest` builds against core 3.3.11 with the Library Manager GFX 1.6.7.
- **Strapping and other dual-use pins.** GPIO4/5 (LCD RST/CS), GPIO8 (SDA), GPIO9 (BOOT) and GPIO15 (PA_CTRL) are strapping pins. GPIO16/17 double as UART0 TX/RX on the exposed pads. The board holds all of them at safe levels during reset. Details are in `pins.h`.

## Known open items

Bench checks still waiting on hardware, and the optimizations that depend on them, are tracked in [`docs/01_PENDING_BENCH_CHECKS.md`](docs/01_PENDING_BENCH_CHECKS.md). The plan to replace the text-list screen with a graphical UI is in [`docs/02_UI_REDESIGN_PLAN.md`](docs/02_UI_REDESIGN_PLAN.md), with mockups under `docs/ui_mockups/` rendered by `tools/render_ui_mockups.py`.

- **LCD test is a weak check**: `SelfTest.ino`'s LCD test (around line 74) only asserts `gfx->width() == LCD_W && gfx->height() == LCD_H` — that's an object property fixed at construction time, true regardless of whether the physical SPI wiring is actually correct. It did not catch the `PIN_LCD_MOSI`/`PIN_LCD_SCLK` transposition in `pins.h` (found and fixed 2026-08-25). Any future LCD-related PASS from this specific test should be read with that caveat unless separately eyeballed on the physical screen.
- **I2C device at 0x40**: resolved. It's the ES7210 mic ADC (`U6` on the schematic), and the official `01_factory` firmware uses it as the only capture path; see the corrected I2C row above.
- **SPI2 bus ownership (found 2026-12-05; fixed in code the same day with the user's explicit approval; bench-confirmed by V3 on 2026-12-06, E2)**:
  - *The bug.* `test_sdcard()` used to create a second, local `SPIClass sdSPI(FSPI)` on the controller the LCD was already using; the C6 has only one general-purpose SPI. When the function returned, that object's destructor called `end()`, which detaches GPIO1/2/16 (core 3.3.11, `SPI.cpp`). So the LCD probably stopped updating for the tests after the SD test.
  - *The fix.* `spi_bus_begin()` now brings the bus up once at the start of `setup()` (SCLK 1, MISO 16, MOSI 2), with both CS lines driven HIGH first. The LCD and `SD.begin(PIN_SD_CS, SPI, ...)` share the global `SPI` object, which is how the official BSP's `bsp_spi.c` does it. The SD mount logic itself (5 attempts at 400 kHz) is unchanged.
  - *Rule.* Never create a second `SPIClass` on FSPI and never call `SPI.end()`.
- **SD card mount reliability**: unresolved flakiness (see table above). **Do not re-debug this unless the user explicitly asks** — pins and init frequency are already bench-confirmed correct, so further diagnosis needs hands-on hardware checks (different card, PC card reader) rather than more code changes.
- **Battery ADC ratio**: needs a multimeter-calibrated data point (read raw ADC at a known battery voltage) before `raw ADC` can be turned into millivolts. **Not being pursued — do not work on this unless the user explicitly brings it up.**
- **Audio playback/record**: not covered here. The test only checks that the ES8311 and ES7210 answer on I2C, not that the I2S link actually plays or captures audio. Playback goes ESP → ES8311 → NS4150B amp (PA_CTRL=GPIO15). Record goes 2 mics → ES7210 → GPIO21 (TDM). `firmware/ESP32-C6-LCD-0.85_FactoryOnly_20260507.bin` (the factory image, or the matching ESP-IDF `01_factory` example) runs the full record/playback path if you need to test it.
