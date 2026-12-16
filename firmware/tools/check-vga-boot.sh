#!/bin/bash
set -eu
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd -P)"
BUILD="$(dirname "$HERE")/build/native"
for path in device headless; do
  install -m 644 "$BUILD/display-modes.img" "$BUILD/vga-boot.img"
  "$BUILD/vga-boot" "$BUILD/bios.bin" "$BUILD/vgabios.bin" "$BUILD/vga-boot.img" "$path"
done
"$BUILD/boot-marks" "$BUILD/bios.bin" "$BUILD/vgabios.bin" "$BUILD"
