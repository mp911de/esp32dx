#!/bin/bash
set -eu
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd -P)"
ROOT="$(dirname "$HERE")"
OUT="$ROOT/build/stress"
[ "$#" -eq 0 ] || { echo 'Usage: check-stress.sh'; exit 2; }
rm -rf "$OUT"
python3 -I "$ROOT/native/device-suite.py" stress --mac "$ROOT/build/mac/esp386dx.elf" --output "$OUT"
