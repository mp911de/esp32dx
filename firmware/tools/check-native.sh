#!/bin/bash
set -eu
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd -P)"
ROOT="$(dirname "$HERE")"
BUILD="$ROOT/build/native"
LOG="$ROOT/build/native.log"
EXPECT='A:\>'
TIMEOUT=60
SCREENSHOT="$BUILD/freedos.ppm"

usage() {
  printf '%s\n' 'Usage: check-native.sh [--expect TEXT] [--timeout SECONDS] [--screenshot FILE]'
  exit 2
}

while [ "$#" -gt 0 ]; do
  [ "$#" -ge 2 ] || usage
  case "$1" in
    --expect) EXPECT="$2" ;;
    --timeout) TIMEOUT="$2" ;;
    --screenshot) SCREENSHOT="$2" ;;
    *) usage ;;
  esac
  shift 2
done

PROOF_SINCE="$(date +%s)"
trap 'python3 "$ROOT/tools/gate-proof.py" check-native $? "$PROOF_SINCE" "$(dirname "$SCREENSHOT")"' EXIT
cd "$ROOT"
mkdir -p build
if ! cmake --workflow --preset native > "$LOG" 2>&1; then
  cat "$LOG"
  exit 1
fi
echo 'ok   build    native Apple clang C11'
"$BUILD/check-screen"
cp "$BUILD/freedos.img" "$BUILD/freedos-run.img"
rc=0
"$BUILD/esp386dx-native" \
  --bios "$BUILD/bios.bin" \
  --vga-bios "$BUILD/vgabios.bin" \
  --floppy "$BUILD/freedos-run.img" \
  --key-after 'Do you want to proceed [Y,N]?' --scan-codes 49,28 \
  --expect "$EXPECT" --timeout "$TIMEOUT" --screenshot "$SCREENSHOT" \
  > "$BUILD/guest.log" 2>&1 || rc=$?
sed -n '/^Guest text screen:/,$p' "$BUILD/guest.log"
if [ "$rc" -ne 0 ]; then
  tail -n 8 "$BUILD/guest.log"
fi
exit "$rc"
