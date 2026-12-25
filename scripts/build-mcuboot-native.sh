#!/bin/bash
# Builds MCUboot as a native_sim program for the update tests. It has the options of the nRF54L15
# build: swap using offset, Ed25519, downgrade prevention, memory without erase. It works on the
# flash file of the sample fw_update.
#
# The program ends with a crash after "Jumping to the first image slot": it cannot start an image.
# The test (sim/system.py) reads the messages before that and the flash file.
set -eu
. "$(dirname "$0")/env.sh"
export ZEPHYR_TOOLCHAIN_VARIANT=host
S=$SDK_DIR/samples
cmake -GNinja -B "$DOVECAVE_SDK_BUILD/mcuboot" -S "$MCUBOOT/boot/zephyr" -DBOARD=$SIM_BOARD \
    -DEXTRA_CONF_FILE="$S/fw_update/sysbuild/mcuboot.conf" \
    -DEXTRA_DTC_OVERLAY_FILE="$S/fw_update/boards/native_sim_native_64.overlay" \
    -DCONFIG_FLASH_SIMULATOR_EXPLICIT_ERASE=n \
    -DCONFIG_BOOT_SWAP_USING_OFFSET=y \
    -DCONFIG_BOOT_SIGNATURE_TYPE_ED25519=y \
    "-DCONFIG_BOOT_SIGNATURE_KEY_FILE=\"$DOVECAVE_SDK_BUILD/keys/boot.pem\""
ninja -C "$DOVECAVE_SDK_BUILD/mcuboot"
