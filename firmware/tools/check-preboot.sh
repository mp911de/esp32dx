#!/bin/bash
set -eu
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd -P)"
ROOT="$(dirname "$HERE")"
OUT="$ROOT/build/preboot-gate"
START="$(date +%s)"
finish() {
  status=$?
  python3 "$HERE/gate-proof.py" check-preboot "$status" "$START" "$OUT"
}
trap finish EXIT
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
(cd "$OUT" && shasum -a 256 -c "$ROOT/native/preboot.sha256" > /dev/null)
echo 'ok   the Pre-boot screen and Splash screen frames match their pins'
python3 "$ROOT/native/preboot-check.py" "$ROOT/build/mac/esp386dx.elf" "$OUT" \
  "$ROOT/build/native/machine/probe-reset.img" "$ROOT/build/native/freedos.img"
