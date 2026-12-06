#!/usr/bin/env bash
# Flash DeskOS (otadata + app0 by default) after checking it is an ESP32-C6 image,
# then record a time-limited boot log.
#   PORT=/dev/cu.usbmodemXXXX bash Desk/tools/flash.sh [log-name]
set -euo pipefail
cd "$(dirname "$0")/../.."
PY=${PY:-$HOME/.venvs/esp32-c6/bin/python}
PORT=${PORT:-$(ls /dev/cu.usbmodem* | head -1)}
IMG=${IMG:-build/DeskOS/DeskOS.ino.merged.bin}
NAME=${1:-boot}
INFO=$("$PY" -m esptool --chip esp32c6 image-info "$IMG")
echo "$INFO" | grep "Chip ID: 13" >/dev/null || { echo "ERROR: $IMG is not an ESP32-C6 image"; exit 1; }
shasum -a 256 "$IMG"
shasum -a 256 "$(dirname "$IMG")/DeskOS.ino.bin"
if [ "${FULL:-0}" = "1" ]; then
    # Whole 8 MB image: erases NVS (settings, Wi-Fi, paired phones) and all installed apps.
    "$PY" -m esptool --chip esp32c6 --port "$PORT" --baud 1152000 write-flash 0x0 "$IMG" 2>&1 | grep -E "Wrote|Hash|rror"
elif [ "${BOOTSTRAP:-0}" = "1" ]; then
    # Bootstrap: bootloader + partition table + otadata + app0 only; NVS and /fs (apps, data) are kept.
    D=$(dirname "$IMG")
    BOOT_APP0=$(ls ~/Library/Arduino15/packages/esp32/hardware/esp32/*/tools/partitions/boot_app0.bin | tail -1)
    "$PY" -m esptool --chip esp32c6 --port "$PORT" --baud 1152000 write-flash \
        0x0 "$D/DeskOS.ino.bootloader.bin" 0x8000 "$D/DeskOS.ino.partitions.bin" \
        0xe000 "$BOOT_APP0" 0x10000 "$D/DeskOS.ino.bin" 2>&1 | grep -E "Wrote|Hash|rror"
else
    D=$(dirname "$IMG")
    APP_INFO=$("$PY" -m esptool --chip esp32c6 image-info "$D/DeskOS.ino.bin")
    echo "$APP_INFO" | grep "Chip ID: 13" >/dev/null || { echo "ERROR: app image is not ESP32-C6"; exit 1; }
    # Also reset otadata to "boot app0": after a phone OTA the board may be running
    # app1, and writing only app0 would leave it booting the old app1 image.
    BOOT_APP0=$(ls ~/Library/Arduino15/packages/esp32/hardware/esp32/*/tools/partitions/boot_app0.bin | tail -1)
    "$PY" -m esptool --chip esp32c6 --port "$PORT" --baud 1152000 write-flash \
        0xe000 "$BOOT_APP0" 0x10000 "$D/DeskOS.ino.bin" 2>&1 | grep -E "Wrote|Hash|rror"
fi
LOG="Desk/logs/${NAME}_$(date +%Y%m%d_%H%M%S).log"
"$PY" SelfTest/tools/serial_capture.py "$PORT" "$LOG" --seconds ${SECONDS_CAP:-25} --until "[BOOT] ready" 2>&1 | tail -1
echo "log: $LOG"
