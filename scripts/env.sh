# shellcheck shell=bash disable=SC2034
# Common settings of the scripts in this directory. Source it. It works in the container of
# container.sh and on a Linux computer with the same tools.
SDK_DIR=$(cd "$(dirname "$0")/.." && pwd)
export COURIER_CORE_DIR=${COURIER_CORE_DIR:-$(cd "$SDK_DIR/../courier" && pwd)}
export COURIER_ZEPHYR_DIR=${COURIER_ZEPHYR_DIR:-$(cd "$SDK_DIR/../courier-zephyr" && pwd)}
export ZEPHYR_BASE=${ZEPHYR_BASE:?path to zephyr/}
export PATH=${CARGO_HOME:-$HOME/.cargo}/bin:$PATH
# Builds and logs. In the container: in the cache volume.
if [ -z "${DOVECAVE_SDK_BUILD:-}" ]; then
    if [ -d /cache ]; then
        DOVECAVE_SDK_BUILD=/cache/dovecave-build
    else
        DOVECAVE_SDK_BUILD=$SDK_DIR/build
    fi
fi
export DOVECAVE_SDK_BUILD
PYTHON=${DOVECAVE_SDK_PYTHON:-$([ -x /cache/venv/bin/python ] && echo /cache/venv/bin/python || echo python3)}
MCUBOOT=${MCUBOOT:-$ZEPHYR_BASE/../bootloader/mcuboot}
SIM_BOARD=native_sim/native/64
mkdir -p "$DOVECAVE_SDK_BUILD"
