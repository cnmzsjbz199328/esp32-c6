#!/usr/bin/env bash
# Build an isolated Arduino SDK; never replace the user's installed core.
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
SDK_WORK=${DESK_SDK_WORK:-/tmp/c6desk-toolchains}
for tool in git uv gsed gawk grealpath jq; do
    command -v "$tool" >/dev/null || { echo "Missing SDK build dependency: $tool"; exit 1; }
done
mkdir -p "$SDK_WORK"
SDK_WORK=$(cd "$SDK_WORK" && pwd -P)
[[ "$SDK_WORK" != *" "* ]] || { echo "SDK work path must not contain spaces"; exit 1; }
checkout() {
    local url=$1 dest=$2 rev=$3
    [ -d "$dest/.git" ] || git clone --filter=blob:none "$url" "$dest"
    git -C "$dest" diff --quiet && git -C "$dest" diff --cached --quiet || { echo "Dirty SDK source: $dest"; exit 1; }
    git -C "$dest" checkout "$rev"
}
checkout https://github.com/espressif/esp32-arduino-lib-builder.git "$SDK_WORK/lib-builder" ee57070cc8571c488a64b8ef028684acdc6ff5e2
checkout https://github.com/espressif/esp-idf.git "$SDK_WORK/lib-builder/esp-idf" b774170ff46c393eeb5e495ea37936038d3f4f4f
checkout https://github.com/espressif/arduino-esp32.git "$SDK_WORK/lib-builder/components/arduino" 0d7a8614b4f82d1e37874cf56281a36f8cb0b92f
checkout https://github.com/hathach/tinyusb.git "$SDK_WORK/lib-builder/components/arduino_tinyusb/tinyusb" 53f8c53c2cbd73a91a172f1ae35e9abc00eb5075
git -C "$SDK_WORK/lib-builder/esp-idf" submodule update --init --recursive --depth 1
BASE_PY=$(uv python find 3.12)
[ -x "$SDK_WORK/pyenv/bin/python" ] || uv venv --python "$BASE_PY" "$SDK_WORK/pyenv"
uv pip install --python "$SDK_WORK/pyenv/bin/python" cmake==4.5.1 ninja==1.13.2
export IDF_TOOLS_PATH="$SDK_WORK/idf-tools"
export IDF_PATH="$SDK_WORK/lib-builder/esp-idf"
"$BASE_PY" "$IDF_PATH/tools/idf_tools.py" install --targets=esp32c6
"$BASE_PY" "$IDF_PATH/tools/idf_tools.py" install-python-env
export PATH="$SDK_WORK/pyenv/bin:$PATH"
export IDF_CCACHE_ENABLE=0
export CHIP_VARIANT=esp32c6
unset GITHUB_TOKEN
cd "$SDK_WORK/lib-builder"
cp "$ROOT/Desk/tools/sdkconfig.desk" configs/defconfig.desk
cp "$ROOT/Desk/tools/sdk.dependencies.lock" dependencies.lock
# Existing sdkconfig values otherwise take precedence over new defaults.
rm -f sdkconfig
source "$IDF_PATH/export.sh"
CONFIGS="configs/defconfig.common;configs/defconfig.esp32c6;configs/defconfig.debug_default;configs/defconfig.qio;configs/defconfig.80m;configs/defconfig.desk"
idf.py -DIDF_TARGET=esp32c6 -DSDKCONFIG_DEFAULTS="$CONFIGS" idf-libs
# copy-libs moves the generated header into the SDK; recreate it before
# requesting the independent bootloader target in the same build directory.
idf.py reconfigure copy-bootloader
SDK="$SDK_WORK/lib-builder/out/tools/esp32-arduino-libs/esp32c6"
grep -q '^CONFIG_SPI_FLASH_AUTO_SUSPEND=y$' "$SDK/sdkconfig"
if grep -q '^CONFIG_SPI_FLASH_FORCE_ENABLE_.*=y$' "$SDK/sdkconfig"; then
    echo "Refusing an SDK that bypasses hardware suspend capability checks"
    exit 1
fi
grep -q '^CONFIG_IDF_TARGET="esp32c6"$' "$SDK/sdkconfig"
grep -q '^CONFIG_SPI_FLASH_SUSPEND_TSUS_VAL_US=50$' "$SDK/sdkconfig"
if grep -Eq '^CONFIG_SPI_FLASH_(DISABLE_SCHEDULER_IN_SUSPEND|ROM_IMPL)=y$' "$SDK/sdkconfig"; then
    echo "Refusing incompatible flash scheduling configuration"
    exit 1
fi
{
    for tree in . esp-idf components/arduino components/arduino_tinyusb/tinyusb; do
        printf '%s ' "$tree"
        git -C "$tree" rev-parse HEAD
        git -C "$tree" diff --stat
    done
    git -C esp-idf submodule status --recursive
    shasum -a 256 dependencies.lock "$SDK/sdkconfig" "$ROOT/Desk/tools/sdkconfig.desk"
} > "$SDK/desk-sdk-provenance.txt"
mkdir -p "$ROOT/build"
printf '%s\n' "$SDK" > "$ROOT/build/desk_sdk_path"
echo "SDK ready: $SDK"
