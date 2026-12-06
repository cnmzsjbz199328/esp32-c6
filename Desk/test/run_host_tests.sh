#!/usr/bin/env bash
# Host tests for Desk (E1). UBSan only: on this Mac (Apple clang 17) ASan test
# binaries spin before main() (see SelfTest/docs/03_TESTING.md), so it is not used.
# Every binary runs under a hard time limit.
set -euo pipefail
cd "$(dirname "$0")/.."
ROOT=$(pwd)
OUT="${OUT:-/tmp/desk_host_build}"
mkdir -p "$OUT"
SAN="-fsanitize=undefined -fno-sanitize-recover=undefined -g -O1"
CC=${CC:-cc}
CXX=${CXX:-c++}

limit() {  # limit <seconds> <cmd...>
    local s=$1; shift
    perl -e 'alarm shift; exec @ARGV' "$s" "$@"
}

# Lua (C) objects, built once per run.
LUA_OBJS=()
for f in DeskOS/src/lua/*.c; do
    o="$OUT/lua_$(basename "${f%.c}").o"
    if [ ! -f "$o" ] || [ "$f" -nt "$o" ] || [ DeskOS/src/lua/luaconf.h -nt "$o" ]; then
        $CC -std=gnu99 $SAN -w -c "$f" -o "$o"
    fi
    LUA_OBJS+=("$o")
done
CJSON_O="$OUT/cjson.o"
$CC -std=gnu99 -O1 -g -w -c test/third_party/cjson/cJSON.c -o "$CJSON_O"

fail=0
run() {  # run <name> <timeout> <sources...>
    local name=$1 to=$2; shift 2
    $CXX -std=c++17 $SAN -Wall -Wextra -Wno-unused-parameter -I test/third_party/cjson "$@" \
        "${LUA_OBJS[@]}" "$CJSON_O" -o "$OUT/$name"
    if ! limit "$to" "$OUT/$name"; then
        echo "*** $name FAILED"
        fail=1
    fi
}

run rt_test 120 test/host/rt_test.cpp DeskOS/src/rt/runtime.cpp
for t in test/host/*_test.cpp; do
    n=$(basename "${t%.cpp}")
    [ "$n" = rt_test ] && continue
    run "$n" 60 "$t" $(sed -n 's#^// SOURCES: ##p' "$t")
done

if [ $fail -ne 0 ]; then
    echo "host tests: FAILED"
    exit 1
fi
echo "host tests: all passed"
