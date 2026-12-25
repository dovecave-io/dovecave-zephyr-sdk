#!/bin/sh
# Runs a sample without hardware: device, gateway and server on this computer, in a container.
#
#   scripts/demo.sh [dovecave|diagnostics|fw_update] [west workspace]
#
# The workspace is the directory that contains zephyr/. Default: the parent directory of this
# repository. Needs Docker. container.sh describes the environment variables.
set -eu
D=$(cd "$(dirname "$0")" && pwd)
SAMPLE=${1:-diagnostics}
[ $# -lt 1 ] || shift
"$D/container.sh" "$@"
NAME=${DOVECAVE_SDK_CONTAINER:-dovecave-sdk}
S=/courier-ws/dovecave-zephyr-sdk/scripts
echo "Building the sample $SAMPLE, the server and the gateway. The first build takes some minutes."
docker exec "$NAME" "$S/build-demo.sh" "$SAMPLE"
TTY=
[ ! -t 0 ] || TTY=-t
# shellcheck disable=SC2086
exec docker exec -i $TTY "$NAME" /cache/venv/bin/python "$S/sim/demo.py" \
    --build /cache/dovecave-build --seconds "${DEMO_SECONDS:-0}" "$SAMPLE"
