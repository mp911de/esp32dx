#!/bin/bash
set -eu
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd -P)"
ROOT="$(dirname "$HERE")"
BUILD="$ROOT/build/native"
PROOF_SINCE="$(date +%s)"
trap 'python3 "$HERE/gate-proof.py" check-bad-states $? "$PROOF_SINCE" "$BUILD/device"' EXIT
trap 'exit 143' TERM
[ "$#" -eq 0 ] || { echo 'Usage: check-bad-states.sh'; exit 2; }
"$ROOT/native/device-frames.sh" "$BUILD"
(cd "$BUILD/device" && shasum -a 256 -c "$ROOT/native/device-frames.sha256" > /dev/null)
echo 'ok   the bad-state frames match their pins'
