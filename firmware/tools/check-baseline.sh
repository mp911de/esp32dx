#!/bin/bash
set -eu
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd -P)"
ROOT="$(dirname "$HERE")"
BUILD="$ROOT/build/native"
OUTPUT="$BUILD/baseline"
PROOF_SINCE="$(date +%s)"
trap 'python3 "$ROOT/tools/gate-proof.py" check-baseline $? "$PROOF_SINCE" "$OUTPUT" "$OUTPUT/windows-sound.wav" "$OUTPUT/audio-midi.wav"' EXIT
trap 'exit 143' TERM

[ "$#" -eq 0 ] || { echo 'Usage: check-baseline.sh'; exit 2; }
cd "$ROOT"
mkdir -p "$OUTPUT"
python3 -I "$ROOT/native/baseline.py" "$BUILD" --verify
python3 -I "$ROOT/native/claims.py" "$ROOT/native/baseline.claims" "$OUTPUT" "$BUILD/read-text"
