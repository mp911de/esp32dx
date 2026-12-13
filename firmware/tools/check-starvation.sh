#!/bin/bash
set -u
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd -P)"
ROOT="$(dirname "$HERE")"
OUT="$ROOT/build/starvation"
[ "$#" -eq 0 ] || { echo 'Usage: check-starvation.sh'; exit 2; }
mkdir -p "$OUT"
ESP386_STARVE=1 "$ROOT/build/mac/esp386dx.elf" > "$OUT/mac.log" 2>&1
status=$?
if [ "$status" -eq 0 ] && grep -aq '^Starvation test passed$' "$OUT/mac.log"; then
  echo "check-starvation passed: $OUT/mac.log"
  exit 0
fi
grep -a 'Starvation' "$OUT/mac.log"
echo "check-starvation FAILED with status $status: $OUT/mac.log"
exit 1
