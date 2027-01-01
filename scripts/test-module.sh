#!/bin/bash
# Runs the tests of the module: messages of the contract, client, functions of the product,
# diagnostics, stack walk on a Cortex-M33 in QEMU. docs/testing.md describes them.
#
#   scripts/test-module.sh [test...]          default: all, two at a time (JOBS)
#
# Logs: $DOVECAVE_SDK_BUILD/<test>.log. Exit code 0 if every test passed.
set -u
. "$(dirname "$0")/env.sh"
T=$SDK_DIR/tests
OUT=$DOVECAVE_SDK_BUILD

build() { # name board source [cmake args]
    local name=$1 board=$2 source=$3
    shift 3
    [ -f "$OUT/t_$name/build.ninja" ] ||
        cmake -GNinja -B "$OUT/t_$name" -S "$source" -DBOARD="$board" "$@" || return 1
    ninja -C "$OUT/t_$name"
}
native() { # name source-directory [cmake args]
    local name=$1 dir=$2
    shift 2
    build "$name" $SIM_BOARD "$T/$dir" "$@" && timeout 600 "$OUT/t_$name/zephyr/zephyr.exe" $FLASH
}
contract() {
    python3 "$T/contract/contract_test.py" "$T/contract/vectors.json" "$T/contract/config-json.json"
}
client() { native client client; }
api() {
    # Python of the build: run.py needs pyelftools.
    python3 "$T/api/codec_test.py" && native api api &&
        python3 "$T/api/run.py" "$OUT/t_api"
}
diagnostics() { native diagnostics diagnostics; }
diagnostics_reset() {
    build diagnostics_reset $SIM_BOARD "$T/diagnostics_reset" &&
        timeout 900 python3 "$T/diagnostics_reset/run.py" \
            "$OUT/t_diagnostics_reset/zephyr/zephyr.exe"
}
diagnostics_trace() {
    ZEPHYR_TOOLCHAIN_VARIANT=zephyr build diagnostics_trace mps2/an521/cpu0 \
        "$T/diagnostics_trace" &&
        timeout 300 python3 "$T/diagnostics_trace/run.py" \
            "$OUT/t_diagnostics_trace/zephyr/zephyr.elf" \
            "$(sed -n 's/^CMAKE_OBJCOPY:.*=\(.*\)objcopy$/\1/p' \
                "$OUT/t_diagnostics_trace/CMakeCache.txt")"
}
one() {
    if "$1" >"$OUT/$1.log" 2>&1; then
        echo "PASS $1"
    else
        echo "FAIL $1 ($OUT/$1.log)"
        tail -5 "$OUT/$1.log"
        return 1
    fi
}
export ZEPHYR_TOOLCHAIN_VARIANT=host
export FLASH=-flash_in_ram
export T OUT SDK_DIR SIM_BOARD
export -f build native contract client api diagnostics diagnostics_reset diagnostics_trace one
list=("$@")
[ $# -gt 0 ] || list=(contract client api diagnostics diagnostics_reset diagnostics_trace)
printf '%s\n' "${list[@]}" | xargs -P "${JOBS:-2}" -I{} bash -c 'one {}'
