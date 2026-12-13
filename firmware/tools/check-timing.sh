#!/bin/bash
set -eu
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd -P)"
ROOT="$(dirname "$HERE")"
BUILD="$ROOT/build/native"
RUNS="$BUILD/timing"
PROOF_SINCE="$(date +%s)"
trap 'python3 "$ROOT/tools/gate-proof.py" check-timing $? "$PROOF_SINCE" "$RUNS"' EXIT
trap 'exit 143' TERM

[ "$#" -eq 0 ] || { echo 'Usage: check-timing.sh'; exit 2; }
cd "$BUILD"
mkdir -p "$RUNS"
"$BUILD/queue-test"
install -m 644 "$BUILD/machine/probe-timing.img" "$RUNS/irq-timing.img"
"$BUILD/irq-timing" "$RUNS/irq-timing.img"
modes=(16mhz 25mhz 33mhz 40mhz default)
previous=default
for mode in "${modes[@]}"; do
  for core in boot-timing boot-timing-interpreter; do
    "$BUILD/$core" "$previous" "$mode" off
    "$BUILD/$core" "$previous" "$mode" on
  done
  previous="$mode"
  install -m 644 "$BUILD/machine/probe-timing.img" "$RUNS/timing-$mode.img"
  "$BUILD/esp386dx-native" --bios "$BUILD/bios.bin" --vga-bios "$BUILD/vgabios.bin" \
    --floppy "$RUNS/timing-$mode.img" --speed "$mode" --expect 'TIMING done' --timeout 60 \
    --screenshot "$RUNS/timing-$mode.ppm" > "$RUNS/timing-$mode.log" 2>&1 \
    || { tail -n 20 "$RUNS/timing-$mode.log"; exit 1; }
done
python3 "$ROOT/native/check-timing.py" "$RUNS" "${modes[@]}"
