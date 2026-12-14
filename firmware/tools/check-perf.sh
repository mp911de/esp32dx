#!/bin/bash
set -eu
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd -P)"
ROOT="$(dirname "$HERE")"
usage() {
  echo 'Usage: check-perf.sh [--speed SPEED] [HOST[:PORT]]'
  echo 'SPEED is a key of native/perf-expectations.json, 16mhz by default. Without HOST the Mac process runs.'
  exit 2
}
SPEED=16mhz
TARGET=''
while [ "$#" -gt 0 ]; do
  case "$1" in
    --speed) [ "$#" -ge 2 ] || usage; SPEED="$2"; shift 2 ;;
    -*) usage ;;
    *) [ -z "$TARGET" ] || usage; TARGET="$1"; shift ;;
  esac
done
OUT="$ROOT/build/perf-$SPEED"
START="$(date +%s)"
RUN=(--speed "$SPEED" --image "$ROOT/build/native/perf/perf.img" --output "$OUT")
if [ -z "$TARGET" ]; then
  RUN+=(--mac "$ROOT/build/mac/esp386dx.elf")
else
  RUN+=(--target "$TARGET")
fi
rm -rf "$OUT/frames"
trap 'python3 "$HERE/gate-proof.py" "check-perf-$SPEED" $? "$START" "$OUT/frames"' EXIT
trap 'exit 143' TERM
python3 -I "$ROOT/native/perf-suite.py" "${RUN[@]}"
