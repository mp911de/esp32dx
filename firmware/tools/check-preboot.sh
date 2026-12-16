#!/bin/bash
set -eu
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd -P)"
ROOT="$(dirname "$HERE")"
OUT="$ROOT/build/preboot-gate"
START="$(date +%s)"
trap 'python3 "$HERE/gate-proof.py" check-preboot $? "$START" "$OUT"' EXIT
trap 'exit 143' TERM
[ "$#" -eq 0 ] || { echo 'Usage: check-preboot.sh'; exit 2; }
rm -rf "$OUT"
mkdir -p "$OUT"
cd "$ROOT"
"$ROOT/build/native/led-test"
"$ROOT/build/native/preboot-test"
"$ROOT/build/native/preboot-test" "$OUT/preboot.ppm"
for years in 0 16 33; do
  "$ROOT/build/native/preboot-test" splash "$years" "$OUT/splash-$years.ppm"
done
python3 -I "$ROOT/native/claims.py" "$ROOT/native/preboot.claims" "$OUT" "$ROOT/build/native/read-text"
python3 "$ROOT/native/preboot-check.py" "$ROOT/build/mac/esp386dx.elf" "$OUT" \
  "$ROOT/build/native/machine/probe-reset.img" "$ROOT/build/native/freedos.img"
