#!/bin/sh
# Starts the build container of the Courier library with this repository in it.
#
#   scripts/container.sh [west workspace]     start, or keep the running one
#   scripts/container.sh --remove             remove the container, the cache stays
#
# The west workspace is the directory that contains zephyr/. Default: the parent directory of
# this repository. The repositories and the workspace are mounted read-only.
#
# Environment:
#   COURIER_ZEPHYR_DIR       Courier library, default ../courier-zephyr
#   COURIER_CORE_DIR         courier repository, default ../courier
#   DOVECAVE_SDK_CONTAINER   name of the container, default dovecave-sdk
# container.sh of the Courier library describes more variables.
set -eu
SDK_DIR=$(cd "$(dirname "$0")/.." && pwd)
LIB=$(cd "${COURIER_ZEPHYR_DIR:-$SDK_DIR/../courier-zephyr}" 2>/dev/null && pwd) || {
    echo "The repository courier-zephyr is not beside this one. Set COURIER_ZEPHYR_DIR." >&2
    exit 2
}
export COURIER_CONTAINER=${DOVECAVE_SDK_CONTAINER:-dovecave-sdk}
export COURIER_MODULES=$SDK_DIR
[ $# -gt 0 ] || set -- "$SDK_DIR/.."
exec "$LIB/scripts/container.sh" "$@"
