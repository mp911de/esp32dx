#!/bin/bash
set -eu
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd -P)"
ROOT="$(dirname "$HERE")"
OUT="$ROOT/build/startup-gate"
START="$(date +%s)"
trap 'python3 "$HERE/gate-proof.py" check-startup $? "$START" "$OUT"' EXIT
trap 'exit 143' TERM
[ "$#" -eq 0 ] || { echo 'Usage: check-startup.sh'; exit 2; }
mkdir -p "$OUT"
cd "$ROOT"
rm -rf "$OUT/storage-unit"
mkdir -p "$OUT/storage-unit"
"$ROOT/build/native/storage-test" "$OUT/storage-unit"
"$ROOT/build/native/storage-allocation-test"
mkdir -p "$OUT/storage-reader"
"$ROOT/build/native/storage-reader-test" "$OUT/storage-reader"
for port in seek case device; do
  mkdir -p "$OUT/storage-$port"
  "$ROOT/build/native/storage-$port-test" "$OUT/storage-$port"
done
install -m 644 "$ROOT/build/native/cdrom/first.iso" "$OUT/first.iso"
"$ROOT/build/native/storage-cdrom-test" "$ROOT/build/native/bios.bin" "$ROOT/build/native/vgabios.bin" "$OUT/first.iso"
for mode in disk floppy bios empty-bios empty-floppy; do
  mkdir -p "$OUT/construction-$mode"
  "$ROOT/build/native/storage-construction-test" "$mode" "$ROOT/build/native/bios.bin" "$ROOT/build/native/vgabios.bin" "$OUT/construction-$mode"
done
"$ROOT/build/native/storage-rom-test" "$ROOT/build/native/bios.bin" "$ROOT/build/native/vgabios.bin"
mkdir -p "$OUT/storage-error"
"$ROOT/build/native/storage-error-test" "$ROOT/build/native/bios.bin" "$ROOT/build/native/vgabios.bin" "$OUT/storage-error"
python3 "$ROOT/native/card-error-check.py" "$ROOT/build/mac/esp386dx.elf" "$ROOT/build/native" "$OUT"
python3 "$ROOT/native/console-check.py" "$ROOT/build/mac/esp386dx.elf" "$OUT"
