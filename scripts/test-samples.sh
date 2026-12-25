#!/bin/bash
# Runs the end-to-end tests of the samples: sim/system.py describes them. No radio and no board.
#
#   scripts/test-samples.sh [scenario...]     default: all, two at a time (JOBS)
#
# Logs: $DOVECAVE_SDK_BUILD/system-<scenario>.log. Exit code 0 if every scenario passed.
set -eu
. "$(dirname "$0")/env.sh"
list=("$@")
[ $# -gt 0 ] || list=(dovecave diagnostics update trial refusal attack)
for s in $(printf '%s\n' "${list[@]}" |
    sed 's/^\(update\|trial\|refusal\|attack\)$/fw_update/' | sort -u); do
    "$SDK_DIR/scripts/build-demo.sh" "$s"
done
WORK=$(mktemp -d)
trap 'rm -rf "$WORK"' EXIT
export SDK_DIR WORK PYTHON
one() {
    local name=$1 port=$2 log=$DOVECAVE_SDK_BUILD/system-$1.log
    if timeout 1500 "$PYTHON" "$SDK_DIR/scripts/sim/system.py" --build "$DOVECAVE_SDK_BUILD" \
        --work "$WORK" --port "$port" "$name" >"$log" 2>&1; then
        grep "^PASS" "$log"
    else
        echo "FAIL $name ($log)"
        grep "^ok" "$log" || true
        tail -5 "$log"
        return 1
    fi
}
export -f one
port=9100
for s in "${list[@]}"; do
    echo "$s $port"
    port=$((port + 10))
done | xargs -P "${JOBS:-2}" -L 1 bash -c 'one "$0" "$1"'
