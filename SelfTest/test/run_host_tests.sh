#!/usr/bin/env bash
# Build and run the host tests for SelfTest's pure-logic layer (st_model,
# input). Also runs the theme-token check. Exit code 0 = all passed.
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
SRC="$HERE/.."
OUT="${TMPDIR:-/tmp}/selftest_host_tests"
mkdir -p "$OUT"
# No AddressSanitizer: on this Mac (Apple clang 17) an ASan build spun at
# 100 % CPU before main() on 2026-12-06. UBSan alone is fine.
c++ -std=c++17 -Wall -Wextra -Werror -O1 -fsanitize=undefined -fno-sanitize-recover=undefined \
  "$HERE/st_model_test.cpp" "$SRC/st_model.cpp" "$SRC/input.cpp" -o "$OUT/st_model_test"
# Bounded run: perl's alarm stands in for coreutils timeout on macOS.
perl -e 'alarm 20; exec @ARGV' "$OUT/st_model_test"
python3 "$SRC/tools/check_ui_theme.py"
