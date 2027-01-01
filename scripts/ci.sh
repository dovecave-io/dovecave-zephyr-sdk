#!/bin/sh
# All checks of this repository. The workflow ci.yml calls the same script, one step per job.
# Needs Docker.
#
#   scripts/ci.sh [--steps "step..."] [west workspace]
#
#   refs      the references to other repositories: released versions, on main also commits of main.
#             Also the test of provision.py, which needs no container
#   twister   tests with a testcase.yaml, and builds of the samples for native_sim and nRF54L15
#   module    the tests that Twister does not contain
#   samples   the samples against the gateway and the server, with MCUboot
#   boards    nRF54L15 images with MCUboot and their conditions
#
# It uses a container of its own (dovecave-sdk-ci) and removes it at the end. The cache volume
# stays. container.sh describes the workspace and the environment.
set -u
D=$(cd "$(dirname "$0")" && pwd)
steps="refs twister module samples boards"
if [ "${1:-}" = --steps ]; then
    steps=$2
    shift 2
fi
export DOVECAVE_SDK_CONTAINER=${DOVECAVE_SDK_CONTAINER:-dovecave-sdk-ci}
S=/courier-ws/dovecave-zephyr-sdk/scripts
trap '"$D/container.sh" --remove' EXIT
run() { docker exec -e JOBS="${JOBS:-2}" "$DOVECAVE_SDK_CONTAINER" "$S/$1" ${2:-}; }
# The Courier library and this SDK must name the same commit of the core.
core() { awk '$1 == "url:" { u = $2 } $1 == "revision:" && u ~ /\/courier$/ { print $2 }' "$1"; }
lib=${COURIER_ZEPHYR_DIR:-$D/../../courier-zephyr}/west.yml
if [ -f "$lib" ] && [ "$(core "$lib")" != "$(core "$D/../west.yml")" ]; then
    echo "FAIL: courier-zephyr and this repository name different commits of courier" >&2
    exit 1
fi
failed=0
for step in $steps; do
    echo "--- $step"
    if [ "$step" != refs ]; then "$D/container.sh" "$@" || exit 1; fi
    case $step in
    refs) "$D/test-refs.sh" && python3 "$D/test-provision.py" && "$D/check-refs.sh" --auto ;;
    twister) run test-twister.sh ;;
    module) run test-module.sh "contract api diagnostics_reset diagnostics_trace" ;;
    samples) run test-samples.sh ;;
    boards) run build-boards.sh ;;
    *) echo "unknown step $step" >&2; false ;;
    esac || failed=1
done
[ $failed = 0 ] && echo "PASS $steps" || echo "FAIL"
exit $failed
