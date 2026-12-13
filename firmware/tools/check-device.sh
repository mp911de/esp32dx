#!/bin/bash
set -eu
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd -P)"
ROOT="$(dirname "$HERE")"
BUILD="$ROOT/build/native"
SUITE="$ROOT/native/device-suite.py"
usage() {
  echo 'Usage: check-device.sh [--scenario NAME] [--speed default|16mhz|33mhz|40mhz] [--control wrong-image|silent-network|hung-guest|stopped-firmware] [HOST[:PORT]]'
  echo 'Leniency under Mac load, part of the proof and not of this Gate: native/device-load.sh BUSY RUNS [check-device.sh arguments]'
  exit 2
}
SCENARIO=definition-of-done
SPEED=''
CONTROL=''
TARGET=''
while [ "$#" -gt 0 ]; do
  case "$1" in
    --scenario) [ "$#" -ge 2 ] || usage; SCENARIO="$2"; shift 2 ;;
    --speed) [ "$#" -ge 2 ] || usage; SPEED="$2"; shift 2 ;;
    --control) [ "$#" -ge 2 ] || usage; CONTROL="$2"; SCENARIO="$2"; shift 2 ;;
    -*) usage ;;
    *) [ -z "$TARGET" ] || usage; TARGET="$1"; shift ;;
  esac
done
NAME="device-$SCENARIO${SPEED:+-$SPEED}"
OUT="$ROOT/build/$NAME"
PROOF="$ROOT/build/proof/check-$NAME.svg"

RUN=(--scenario "$SCENARIO" --output "$OUT" --proof "$PROOF"
  --media "baseline=$BUILD/baseline/baseline.img" --media "alleycat=$BUILD/alleycat/game.img" --media "sokoban=$BUILD/sokoban/game.img")
[ -z "$SPEED" ] || RUN+=(--speed "$SPEED")
if [ -n "$CONTROL" ]; then
  while IFS= read -r setting; do [ -z "$setting" ] || RUN+=(--mac-environment "$setting"); done < <(python3 -I "$SUITE" control "$CONTROL" environment)
fi
if [ -z "$TARGET" ]; then
  RUN+=(--mac "$ROOT/build/mac/esp386dx.elf")
else
  RUN+=(--target "$TARGET")
fi
rm -rf "$OUT"
trap 'echo "Proof: $PROOF"' EXIT
trap 'exit 143' TERM
result=0
python3 -I "$SUITE" run "${RUN[@]}" || result=$?
if [ -z "$CONTROL" ]; then
  exit "$result"
fi
[ "$result" -eq 1 ] || { echo "FAIL the control $CONTROL passed, the suite did not see the fault"; exit 1; }
expected="$(python3 -I "$SUITE" control "$CONTROL" expect)"
grep -Fq "$expected" "$OUT/reason.txt" || { echo "FAIL the control $CONTROL failed for another reason than: $expected"; cat "$OUT/reason.txt"; exit 1; }
for part in failure.txt screen.txt status.json console.log screen.svg; do
  [ -s "$OUT/bundle/$part" ] || { echo "FAIL the bundle lacks $part"; exit 1; }
done
echo "ok   control $CONTROL failed as expected: $expected"
echo "Bundle: $OUT/bundle"
