#!/bin/bash
# Builds the samples diagnostics and fw_update for the nRF54L15 DK, and fw_update as the field
# variant too. It checks that a debug port lock in the device image alone does not build. Prints the
# sizes of the linker. The sample dovecave has no MCUboot on this board: test-twister.sh builds it.
#
#   scripts/build-boards.sh
set -u
. "$(dirname "$0")/env.sh"
OUT=$DOVECAVE_SDK_BUILD
failed=0
variant() { # name sample [cmake args]
    local name=$1 sample=$2 log=$OUT/$1.build.log
    shift 2
    rm -rf "${OUT:?}/$name"
    if BUILD=$OUT/$name "$SDK_DIR/scripts/build-sample.sh" "$sample" nrf54l15 "$@" >"$log" 2>&1
    then
        echo "PASS $name"
        awk '$1 == "FLASH:" { f = $2; image = $4 == 62 ? "MCUboot" : "sample" }
            $1 == "RAM:" { printf "  %-8s flash %6d bytes, RAM %6d bytes\n", image, f, $2 }' "$log"
    else
        echo "FAIL $name ($log)"
        failed=1
    fi
}
for s in diagnostics fw_update; do
    variant "$s-nrf54l15" "$s"
done
# The same sample without the module, for its size.
variant diagnostics-off-nrf54l15 diagnostics -DCONFIG_DOVECAVE_DIAGNOSTICS=n \
    -DCONFIG_DOVECAVE_DIAGNOSTICS_LOG=n
variant fw_update-diagnostics-nrf54l15 fw_update -DSB_CONFIG_SAMPLE_DIAGNOSTICS=y
# No image may use the last 4 KB of the RAM, and MCUboot may not erase the RAM.
for i in diagnostics-nrf54l15 fw_update-diagnostics-nrf54l15/fw_update \
    fw_update-diagnostics-nrf54l15/mcuboot; do
    if ! grep -Eq "^RAM +0x0*20000000 +0x0*3f000 " "$OUT/$i/zephyr/zephyr.map" ||
        ! grep -Eq "^DovecaveDiag +0x0*2003f000 +0x0*1000 " "$OUT/$i/zephyr/zephyr.map" ||
        grep -q "^CONFIG_MCUBOOT_CLEANUP_RAM=y" "$OUT/$i/zephyr/.config"; then
        echo "FAIL $i does not leave the region of the crash record free"
        failed=1
    fi
done
variant fw_update-production-nrf54l15 fw_update -DSB_CONFIG_SAMPLE_PRODUCTION=y
for i in mcuboot fw_update; do
    if ! grep -q "^CONFIG_NRF_APPROTECT_LOCK=y" \
        "$OUT/fw_update-production-nrf54l15/$i/zephyr/.config"; then
        echo "FAIL $i of the field variant does not lock the debug port"
        failed=1
    fi
done
KEYS=$OUT/keys
rm -rf "$OUT/lock_app_only"
if BUILD=$OUT/lock_app_only "$SDK_DIR/scripts/build-sample.sh" fw_update nrf54l15 \
    "-Dfw_update_EXTRA_CONF_FILE=$KEYS/author.conf;$SDK_DIR/samples/fw_update/production.conf" \
    >"$OUT/lock_app_only.build.log" 2>&1; then
    echo "FAIL production.conf alone must not build"
    failed=1
elif grep -q "debug port lock needs MCUboot with the lock" "$OUT/lock_app_only.build.log"; then
    echo "PASS a debug port lock in the device image alone does not build"
else
    echo "FAIL ($OUT/lock_app_only.build.log)"
    failed=1
fi
exit $failed
