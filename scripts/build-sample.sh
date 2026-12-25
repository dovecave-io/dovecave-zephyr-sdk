#!/bin/bash
# Builds one sample in a build directory of its own.
#
#   scripts/build-sample.sh <sample> native_sim|nrf54l15 [cmake arguments]
#
# Output: $DOVECAVE_SDK_BUILD/<sample>-<board>. fw_update takes the test keys of fw-keys.sh, and
# for the nRF54L15 it is built with MCUboot (sysbuild).
set -eu
. "$(dirname "$0")/env.sh"
sample=${1:?sample}
board=${2:?native_sim or nrf54l15}
shift 2
dir=${BUILD:-$DOVECAVE_SDK_BUILD/$sample-$board}
src=$SDK_DIR/samples/$sample
args=("$@")
if [ "$sample" = fw_update ]; then
    KEYS=${DOVECAVE_FW_KEYS:-$DOVECAVE_SDK_BUILD/keys}
    "$SDK_DIR/scripts/fw-keys.sh" "$KEYS"
fi
case $board in
native_sim)
    export ZEPHYR_TOOLCHAIN_VARIANT=host
    [ "$sample" != fw_update ] || args=("-DEXTRA_CONF_FILE=$KEYS/author.conf" "${args[@]}")
    cmake -GNinja -B "$dir" -S "$src" -DBOARD=$SIM_BOARD "${args[@]}"
    ;;
nrf54l15)
    export ZEPHYR_TOOLCHAIN_VARIANT=zephyr
    if [ "$sample" = fw_update ]; then
        cmake -GNinja -B "$dir" -S "$ZEPHYR_BASE/share/sysbuild" -DAPP_DIR="$src" \
            -DBOARD=nrf54l15dk/nrf54l15/cpuapp \
            "-DSB_CONFIG_BOOT_SIGNATURE_KEY_FILE=\"$KEYS/boot.pem\"" \
            "-Dfw_update_EXTRA_CONF_FILE=$KEYS/author.conf" "${args[@]}"
    else
        cmake -GNinja -B "$dir" -S "$src" -DBOARD=nrf54l15dk/nrf54l15/cpuapp "${args[@]}"
    fi
    ;;
*)
    echo "unknown board $board" >&2
    exit 2
    ;;
esac
ninja -C "$dir"
