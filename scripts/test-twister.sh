#!/bin/bash
# Runs the tests with a testcase.yaml on native_sim, and builds the samples for native_sim, and
# diagnostics for the nRF54L15 DK, with Twister of Zephyr. build-boards.sh builds fw_update for the
# board, because it needs keys, and dovecave, because it builds without sysbuild there.
#
#   scripts/test-twister.sh [arguments of twister]
#
# Results: $DOVECAVE_SDK_BUILD/twister.
set -eu
. "$(dirname "$0")/env.sh"
unset ZEPHYR_TOOLCHAIN_VARIANT
exec python3 "$ZEPHYR_BASE/scripts/twister" -T "$SDK_DIR/samples" -T "$SDK_DIR/tests" \
    -p "$SIM_BOARD" -p nrf54l15dk/nrf54l15/cpuapp --inline-logs --clobber-output \
    -j "${JOBS:-2}" --outdir "$DOVECAVE_SDK_BUILD/twister" "$@"
