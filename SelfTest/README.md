# SelfTest

Basic hardware bring-up test for this specific Waveshare ESP32-C6-LCD-0.85 board. Not part of Waveshare's official `Example/` tree — our own addition, modeled on the selftest design used by the ESP32-S3-LCD-0.85 BSP (`../../esp32_test/boards/lcd_085/selftest.cpp`): PASS/WARN/FAIL reporting, I2C bus scan, button idle-state check, LED sweep, SD mount attempt. Only the *test methodology* is borrowed — pin numbers and peripherals are this board's own (see `pins.h`).

## Build & flash

```sh
arduino-cli compile --fqbn esp32:esp32:esp32c6:CDCOnBoot=cdc,FlashSize=8M,PartitionScheme=default_8MB \
  SelfTest --output-dir <build_dir>
python -m esptool --chip esp32c6 --port COMxx --baud 1152000 write_flash 0x0 <build_dir>/SelfTest.ino.merged.bin
```

Requires the Library Manager versions of `GFX Library for Arduino` and `FastLED` (not the ones bundled under `Example/Arduino/libraries/` — see `../CLAUDE.md`).

Results print over serial (115200 baud) on boot and also paint a PASS/WARN/FAIL list on the LCD. `loop()` then just logs BOOT/PLUS button press/release edges to serial, for a live continuity check.

## Verification snapshot (2026-08-24, this board)

| Test | Result | Notes |
|---|---|---|
| LCD (ST7735, 128×128) | PASS | Ran with `PIN_LCD_MOSI`/`PIN_LCD_SCLK` transposed in `pins.h` (fixed 2026-08-25 to MOSI=2/SCLK=1, matching `04_gfx_helloworld.ino`'s `Arduino_HWSPI(dc, cs, sck, mosi, miso)` call and cross-confirmed against the sibling `esp32-c6-hub` project's visual pixel test) — see caveat below on what this PASS actually checked |
| Backlight (GPIO6) | PASS | Visual only |
| I2C scan | PASS | Found `0x18` (ES8311, expected) **and `0x40`** — identified 2026-08-25 from the schematic (`hardware/schematics/ESP32-C6-LCD-0.85-Schematics.pdf`, "Codec" sheet): `U6` is an **ES7210** 4-channel mic-array ADC, address-select resistors R33/R34 are unpopulated (NC), giving it the default address `0x40`. It shares the same I2C bus as the ES8311 codec but isn't initialized anywhere in the official `Example/`/BSP source — populated on the PCB but unused by the current firmware. |
| Buttons idle state (BOOT=GPIO9, PLUS=GPIO18) | PASS | Both read HIGH at rest as expected |
| SD card mount | WARN (flaky) | Pins/frequency are correct: mounted successfully once (correct `bsp_spi.h` pins as-declared, 400kHz init speed, 32GB card, 29818 MB). But it then failed repeatedly on later attempts — a soft reset, and a full USB unplug/replug power cycle, each retried 5x — with no root cause pinned down. **Not pursued further per user instruction; don't spend time re-debugging this interface unless explicitly asked.** If it comes up again: try the card in a PC reader (confirm FAT32, not exFAT) or try a different card before suspecting code/pins again — those are already bench-confirmed correct. |
| Battery ADC (GPIO0) | INFO only | Raw ADC ~1403-1405 (12-bit). No bench-calibrated mV conversion ratio exists yet for this board (the S3 board's `×3.0` ratio is not known to apply here) — treat as a relative/liveness signal only, not a real voltage. **Deliberately not being pursued — see open items.** |
| WS2812B LED ×8 (GPIO14) | PASS | Sweep + RGB flood ran without error; color/order needs eyeballing against the physical board (FastLED reported using its `PARLIO` driver backend on this chip) |

**Summary: 5 PASS, 1 WARN (SD, flaky), 0 FAIL.**

## Known open items

- **LCD test is a weak check**: `SelfTest.ino`'s LCD test (around line 74) only asserts `gfx->width() == LCD_W && gfx->height() == LCD_H` — that's an object property fixed at construction time, true regardless of whether the physical SPI wiring is actually correct. It did not catch the `PIN_LCD_MOSI`/`PIN_LCD_SCLK` transposition in `pins.h` (found and fixed 2026-08-25). Any future LCD-related PASS from this specific test should be read with that caveat unless separately eyeballed on the physical screen.
- **I2C device at 0x40**: resolved 2026-08-25 — it's an ES7210 4-mic ADC (`U6` on the schematic), populated but not wired into any official example's init code. Not currently a blocker for anything; only relevant if someone wants to add mic-array capture beyond the ES8311's single mic input.
- **SD card mount reliability**: unresolved flakiness (see table above). **Do not re-debug this unless the user explicitly asks** — pins and init frequency are already bench-confirmed correct, so further diagnosis needs hands-on hardware checks (different card, PC card reader) rather than more code changes.
- **Battery ADC ratio**: needs a multimeter-calibrated data point (read raw ADC at a known battery voltage) before `raw ADC` can be turned into millivolts. **Not being pursued — do not work on this unless the user explicitly brings it up.**
- **Audio playback/record**: not covered here — this only checks the ES8311 answers on I2C, not that the I2S link actually produces/captures audio. `Firmware/01_factory.bin` (or the matching ESP-IDF example) exercises the full record/playback path if that needs testing.
