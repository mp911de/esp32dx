#!/bin/bash
set -eu
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd -P)"
ROOT="$(dirname "$HERE")"
BUILD="$ROOT/build/native"
OUTPUT="$BUILD/display"
PROOF_SINCE="$(date +%s)"
trap 'python3 "$ROOT/tools/gate-proof.py" check-display $? "$PROOF_SINCE" "$OUTPUT"' EXIT
trap 'exit 143' TERM

[ "$#" -eq 0 ] || { echo 'Usage: check-display.sh'; exit 2; }
cd "$ROOT"
mkdir -p "$OUTPUT"
"$BUILD/display-test"
"$BUILD/display-test-original-shape"
mkdir -p "$OUTPUT/modes"
install -m 644 "$BUILD/display-modes.img" "$OUTPUT/display-modes.img"
"$BUILD/display-modes" "$BUILD/bios.bin" "$BUILD/vgabios.bin" "$OUTPUT/display-modes.img" "$OUTPUT/modes" > "$OUTPUT/modes.log"
cat "$OUTPUT/modes.log"
python3 "$ROOT/tools/gate-proof.py" check-display-modes 0 "$PROOF_SINCE" "$OUTPUT/modes"

{
  "$BUILD/display-render" "$BUILD/dos/boot.ppm" 0 40 720 400 1280 1024 0 "$OUTPUT/01-dos-hdmi.ppm"
  "$BUILD/display-render" "$BUILD/dos/boot.ppm" 0 40 720 400 1200 1920 270 "$OUTPUT/02-dos-panel.ppm"
  "$BUILD/display-render" "$BUILD/windows/program-manager.ppm" 40 0 640 480 1280 1024 0 "$OUTPUT/03-windows-hdmi.ppm"
  "$BUILD/display-render" "$BUILD/windows/program-manager.ppm" 40 0 640 480 1200 1920 270 "$OUTPUT/04-windows-panel.ppm"
  "$BUILD/display-render" "$BUILD/alleycat/started.ppm" 40 40 640 400 1280 1024 0 "$OUTPUT/05-alleycat-hdmi.ppm"
  "$BUILD/display-render" "$BUILD/alleycat/started.ppm" 40 40 640 400 1200 1920 270 "$OUTPUT/06-alleycat-panel.ppm"
  index=10
  for size in 320x200 640x350 640x400 640x480 720x400 800x600 1024x768; do
    width="${size%x*}"
    height="${size#*x}"
    "$BUILD/display-render" - 0 0 "$width" "$height" 1280 1024 0 "$OUTPUT/$index-$size-hdmi.ppm"
    index=$((index + 1))
    "$BUILD/display-render" - 0 0 "$width" "$height" 1200 1920 270 "$OUTPUT/$index-$size-panel.ppm"
    index=$((index + 1))
  done
  "$BUILD/display-render" "$BUILD/dos/boot.ppm" 0 40 720 400 1200 1920 270 "$OUTPUT/30-brightness-panel.ppm" brightness 11
  "$BUILD/display-render" "$BUILD/dos/boot.ppm" 0 40 720 400 1280 1024 0 "$OUTPUT/31-volume-hdmi.ppm" volume 12
  "$BUILD/display-render" "$BUILD/dos/boot.ppm" 0 40 720 400 720 1280 270 "$OUTPUT/32-muted-panel.ppm" muted 12
} > "$OUTPUT/placement.txt"
python3 -I "$ROOT/native/claims.py" "$ROOT/native/display.claims" "$OUTPUT" "$BUILD/read-text"
