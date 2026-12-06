#!/usr/bin/env bash
# ESP32-C6-LCD-0.85: compile a sketch, flash it, and capture a serial log (macOS).
# Covers section 1 of SelfTest/docs/01_PENDING_BENCH_CHECKS.md.
# Tools are installed separately, once, by tools/setup_toolchain.sh.
#
# Usage (from anywhere):
#   bash SelfTest/tools/bench_baseline.sh                  # SelfTest, auto-detect port, 40 s log
#   PORT=/dev/cu.usbmodem1101 SECONDS_LOG=60 bash SelfTest/tools/bench_baseline.sh
#   SKETCH_DIR=SelfTest/bench/BenchChecks LOG_PREFIX=bench bash SelfTest/tools/bench_baseline.sh
#   NO_FLASH=1 bash SelfTest/tools/bench_baseline.sh       # just reset + capture again
set -euo pipefail

WORK="${WORK:-$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)}"
TOOLS="$WORK/SelfTest/tools"
FQBN="esp32:esp32:esp32c6:CDCOnBoot=cdc,FlashSize=8M,PartitionScheme=default_8MB"
CORE_VER="3.3.11"
PY="${PY:-$HOME/.venvs/esp32-c6/bin/python}"
SKETCH_DIR="$(cd "$WORK/${SKETCH_DIR:-SelfTest}" && pwd)"
SKETCH="$(basename "$SKETCH_DIR")"
BUILD="$WORK/build/$SKETCH"                    # build/ is in .gitignore
LOG_DIR="$WORK/SelfTest/logs"
LOG_PREFIX="${LOG_PREFIX:-baseline}"
SECONDS_LOG="${SECONDS_LOG:-40}"
STAMP="$(date +%Y%m%d_%H%M%S)"
LOG="$LOG_DIR/${LOG_PREFIX}_${STAMP}.log"

step() { printf '\n\033[1;36m==> %s\033[0m\n' "$*"; }

step "Repo $WORK, sketch $SKETCH"
[ -f "$SKETCH_DIR/$SKETCH.ino" ] || { echo "$SKETCH_DIR/$SKETCH.ino not found"; exit 1; }
git -C "$WORK" log -1 --format='HEAD %h %cs %s'
git -C "$WORK" status --short

step "Tools (run tools/setup_toolchain.sh first if anything is missing)"
command -v arduino-cli >/dev/null || { echo "arduino-cli missing"; exit 1; }
[ -x "$PY" ] || { echo "Python venv missing: $PY"; exit 1; }
arduino-cli core list | grep -q "esp32:esp32 *$CORE_VER" || { echo "esp32:esp32@$CORE_VER missing"; exit 1; }
"$PY" -m esptool version | tail -1

step "Port"
if [ -z "${PORT:-}" ]; then
  shopt -s nullglob
  ports=(/dev/cu.usbmodem*)
  shopt -u nullglob
  [ "${#ports[@]}" -ge 1 ] || { echo "No /dev/cu.usbmodem* found. Hold BOOT, plug in USB, wait 1-2 s, release, then re-run."; exit 1; }
  [ "${#ports[@]}" -eq 1 ] || { echo "Several ports: ${ports[*]}  -> re-run with PORT=..."; exit 1; }
  PORT="${ports[0]}"
fi
echo "PORT=$PORT"

if [ -z "${NO_FLASH:-}" ]; then
  step "Compile $SKETCH"
  # Sketches under SelfTest/bench/ include SelfTest's pins.h (one source of truth).
  COMPILE_ARGS=()
  case "$SKETCH_DIR" in
    */SelfTest/bench/*) COMPILE_ARGS+=(--build-property 'compiler.cpp.extra_flags="-I{build.source.path}/../.."') ;;
  esac
  # ${arr[@]+...}: bash 3.2 (macOS) treats an empty array as unset under set -u.
  arduino-cli compile --fqbn "$FQBN" "$SKETCH_DIR" --output-dir "$BUILD" ${COMPILE_ARGS[@]+"${COMPILE_ARGS[@]}"}
  BIN="$BUILD/$SKETCH.ino.merged.bin"
  # Capture first: `esptool | grep -q` would SIGPIPE esptool and fail under pipefail.
  INFO="$("$PY" -m esptool --chip esp32c6 image-info "$BIN")"
  grep -i 'chip id' <<<"$INFO"
  grep -q 'Chip ID: 13 (ESP32-C6)' <<<"$INFO" ||
    { echo "image is not tagged Chip ID 13 (ESP32-C6), refusing to flash"; exit 1; }

  step "Flash $BIN at 0x0"
  "$PY" -m esptool --chip esp32c6 --port "$PORT" --baud 1152000 write-flash 0x0 "$BIN"
  sleep 1.5                                   # let USB re-enumerate after esptool's reset
fi

step "Capture serial for ${SECONDS_LOG}s -> $LOG"
mkdir -p "$LOG_DIR"
"$PY" "$TOOLS/serial_capture.py" "$PORT" "$LOG" --seconds "$SECONDS_LOG" ${CAPTURE_ARGS:-}

step "Done"
echo "Log: $LOG"
