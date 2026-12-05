#!/usr/bin/env bash
# One-time toolchain setup on macOS for building/flashing SelfTest.
# Versions are pinned to what the repo was compile- and bench-checked with.
# Safe to re-run: nothing here overwrites an existing arduino-cli config.
set -euo pipefail

CORE_VER="3.3.11"                   # esp32:esp32 core the repo is checked against
GFX_VER="1.6.7"                     # GFX Library for Arduino (Library Manager)
FASTLED_VER="3.10.10"               # FastLED (Library Manager), first bench run 2026-12-06
ESPTOOL_VER="5.7.0"                 # first bench run 2026-12-06
PYSERIAL_VER="3.5"
ARDUINO_CLI_TESTED="1.6"            # Homebrew installs its current version; 1.6.0 was tested
VENV="${VENV:-$HOME/.venvs/esp32-c6}"
PY_BASE="${PY_BASE:-/opt/homebrew/bin/python3.10}"   # esptool 5.x needs Python >= 3.10

command -v brew >/dev/null || { echo "Homebrew not found"; exit 1; }
command -v arduino-cli >/dev/null || brew install arduino-cli
# Homebrew cannot pin a formula version, so only warn when it drifts.
arduino-cli version | grep -q "Version: $ARDUINO_CLI_TESTED\." ||
  echo "WARNING: arduino-cli is not $ARDUINO_CLI_TESTED.x (tested); builds may differ"

CFG="$(arduino-cli config get directories.data 2>/dev/null)/arduino-cli.yaml"
[ -f "$CFG" ] || arduino-cli config init            # never --overwrite
arduino-cli config get board_manager.additional_urls 2>/dev/null | grep -q espressif ||
  arduino-cli config add board_manager.additional_urls \
    https://espressif.github.io/arduino-esp32/package_esp32_index.json
arduino-cli core update-index
arduino-cli core install "esp32:esp32@$CORE_VER"
# Library Manager copies, NOT Example/Arduino/libraries (see CLAUDE.md).
arduino-cli lib install "GFX Library for Arduino@$GFX_VER" "FastLED@$FASTLED_VER"

# Isolated Python for esptool + pyserial; the system python3 is left alone.
command -v uv >/dev/null || brew install uv
[ -x "$VENV/bin/python" ] || uv venv --python "$PY_BASE" "$VENV"
uv pip install --python "$VENV/bin/python" "esptool==$ESPTOOL_VER" "pyserial==$PYSERIAL_VER"

arduino-cli version
arduino-cli core list
arduino-cli lib list
"$VENV/bin/python" -m esptool version
