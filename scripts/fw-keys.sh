#!/bin/sh
# Creates the two keys of the firmware update for tests, if they do not exist:
#
#   scripts/fw-keys.sh [directory]        default: keys/ in this repository, not in git
#
#   boot.pem      Ed25519. Signs the image for MCUboot.
#   author.pem    P-256. Signs the SUIT manifest that a device checks before it loads an image.
#   author.conf   Public author key as a Kconfig fragment for EXTRA_CONF_FILE.
#
# The private keys are files without a passphrase. A product keeps its keys offline.
set -eu
SDK_DIR=$(cd "$(dirname "$0")/.." && pwd)
CORE=${COURIER_CORE_DIR:-$SDK_DIR/../courier}
KEYS=${1:-$SDK_DIR/keys}
mkdir -p "$KEYS"
KEYS=$(cd "$KEYS" && pwd)
export PATH=${CARGO_HOME:-$HOME/.cargo}/bin:$PATH
if [ -z "${COURIER_SUIT_TOOL:-}" ]; then
    T=${DOVECAVE_SDK_BUILD:-$SDK_DIR/build}/host
    (cd "$CORE" && cargo build -q --locked -p courier-suit --features author --target-dir "$T")
    COURIER_SUIT_TOOL=$T/debug/courier-suit-tool
fi
umask 077
[ -f "$KEYS/boot.pem" ] || openssl genpkey -algorithm ed25519 -out "$KEYS/boot.pem"
[ -f "$KEYS/author.pem" ] || "$COURIER_SUIT_TOOL" keygen --key "$KEYS/author.pem" >/dev/null
[ -f "$KEYS/author.conf" ] ||
    echo "CONFIG_DOVECAVE_FW_AUTHOR_KEY=\"$("$COURIER_SUIT_TOOL" public --key "$KEYS/author.pem")\"" \
        >"$KEYS/author.conf"
