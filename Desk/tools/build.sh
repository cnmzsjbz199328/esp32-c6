#!/usr/bin/env bash
# Build DeskOS: regenerate the web page header, compile, check the image.
#   bash Desk/tools/build.sh            -> build/DeskOS/DeskOS.ino.merged.bin
set -euo pipefail
cd "$(dirname "$0")/../.."
PY=${PY:-$HOME/.venvs/esp32-c6/bin/python}
OUT=${OUT:-build/DeskOS}
FQBN="esp32:esp32:esp32c6:CDCOnBoot=cdc,FlashSize=8M,PartitionScheme=custom"
OPT=${DESK_OPT:--O2}
case "$OPT" in -O2|-Os) ;; *) echo "DESK_OPT must be -O2 or -Os"; exit 1 ;; esac
SDK_ARGS=(--build-property "compiler.optimization_flags=$OPT" --build-property "compiler.optimization_flags.release=$OPT")
SDK=${DESK_SDK:-}
if [ -z "$SDK" ] && [ -f build/desk_sdk_path ]; then SDK=$(cat build/desk_sdk_path); fi
if [ -n "$SDK" ]; then
    [ -f "$SDK/sdkconfig" ] || { echo "Missing custom SDK: $SDK"; exit 1; }
    CACHE="$PWD/build/DeskOS-custom-compile"
    SDK_HASH=$({ shasum -a 256 "$SDK/sdkconfig" "$SDK/desk-sdk-provenance.txt"; echo "$OPT"; } | shasum -a 256 | cut -c1-16)
    SDK_ARGS+=(--build-path "$CACHE" --build-property "compiler.sdk.path=$SDK")
    if [ ! -f "$CACHE/.desk-sdk-hash" ] || [ "$(cat "$CACHE/.desk-sdk-hash")" != "$SDK_HASH" ]; then
        SDK_ARGS=(--clean "${SDK_ARGS[@]}")
    fi
    echo "custom SDK: $SDK"
fi
# arduino-cli keeps copies/objects of sketch sources that were deleted; drop them
# so a removed .cpp cannot still be linked (seen 2026-12-06 with placeholders.cpp).
if [ -n "$SDK" ] && [ -d "$CACHE/sketch/src" ]; then
    find "$CACHE/sketch/src" -type f \( -name '*.cpp' -o -name '*.c' -o -name '*.h' \) | while read -r f; do
        rel=${f#"$CACHE/sketch/"}
        [ -e "Desk/DeskOS/$rel" ] || { echo "pruning stale build copy: $rel"; rm -f "$f" "$f".*; }
    done
fi
python3 Desk/tools/gen_web.py
[ -f Desk/tools/gen_builtin.py ] && python3 Desk/tools/gen_builtin.py
mkdir -p "$OUT"
arduino-cli compile --verbose --fqbn "$FQBN" "${SDK_ARGS[@]}" Desk/DeskOS --output-dir "$OUT" --warnings default > "$OUT/compile.log" 2>&1 || { tail -35 "$OUT/compile.log"; exit 1; }
if [ -n "$SDK" ]; then printf '%s\n' "$SDK_HASH" > "$CACHE/.desk-sdk-hash"; fi
grep -v "^$" "$OUT/compile.log" | tail -12
APP="$OUT/DeskOS.ino.bin"
SIZE=$(stat -f%z "$APP")
LIMIT=$((0x280000))
echo "app image: $SIZE bytes of $LIMIT ($((SIZE * 100 / LIMIT))% of one OTA slot)"
[ "$SIZE" -lt "$LIMIT" ] || { echo "ERROR: app image does not fit the 2.5 MB OTA slot"; exit 1; }
INFO=$("$PY" -m esptool --chip esp32c6 image-info "$APP")
echo "$INFO" | grep "Chip ID: 13" >/dev/null || { echo "ERROR: app is not an ESP32-C6 image"; exit 1; }
echo "$INFO" | grep -E "Chip ID|Validation"
