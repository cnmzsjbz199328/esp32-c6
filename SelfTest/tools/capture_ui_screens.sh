#!/usr/bin/env bash
# Capture every SelfTest page from the device canvas into docs/ui_device/
# (P2/P4 evidence). Drives the UI over serial only ('o', '0'..'7', 'e', 'r'),
# so nobody has to touch the board. Board must run the current SelfTest.
# Usage: bash SelfTest/tools/capture_ui_screens.sh [PORT]
set -euo pipefail
WORK="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
PY="${PY:-$HOME/.venvs/esp32-c6/bin/python}"
PORT="${1:-$(ls /dev/cu.usbmodem* | head -1)}"
OUT="$WORK/SelfTest/docs/ui_device"
SHOT="$WORK/SelfTest/tools/serial_screenshot.py"
mkdir -p "$OUT"
shot() { "$PY" "$SHOT" "$PORT" "$OUT/$1.png" --keys "$2" --settle "${3:-0.6}"; }

shot overview o
shot card_0_lcd 0
shot card_0_lcd_grey e
shot card_0_lcd_white e
shot card_1_light 1
shot card_1_light_50 e
shot card_2_audio 2
shot card_3_keys 3
shot card_3_keys_test e
shot card_4_sd 4
shot card_4_sd_retried e 4
shot card_5_wifi 5
shot card_5_wifi_scanning e 0.3
shot card_5_wifi_rescanned "" 8
shot card_6_batt 6 6
shot card_7_led 7
shot card_7_led_chase e
shot overview_after o
# Scan page: rerun, then shoot while the asynchronous Wi-Fi scan keeps the UI alive.
shot scan r 2.5
sleep 6
shot overview_final o
python3 "$WORK/SelfTest/tools/make_device_sheet.py"
