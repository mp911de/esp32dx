#!/bin/bash
set -eu
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd -P)"
ROOT="$(dirname "$HERE")"
BUILD="$ROOT/build/native"
RUNS="$BUILD/pointer/runs"
PROOF_SINCE="$(date +%s)"
trap 'python3 "$ROOT/tools/gate-proof.py" check-pointer $? "$PROOF_SINCE" "$RUNS"' EXIT
trap 'exit 143' TERM

[ "$#" -eq 0 ] || { echo 'Usage: check-pointer.sh'; exit 2; }
cd "$ROOT"
rm -rf "$RUNS"
mkdir -p "$RUNS"
"$BUILD/input-test"
"$BUILD/pointer-test"
"$BUILD/display-test"
install -m 644 "$BUILD/windows/wfw311.img" "$RUNS/disk.img"
install -m 644 "$BUILD/pointer/driver.img" "$RUNS/driver.img"

steps=()
seen=()
wait_for() { seen=(--after-pixel "$(($1 + 40)),$2,$3"); }
point() { steps+=("${seen[@]}" --point "$(($1 * 65535 / 639)),$(($2 * 65535 / 479)),$3"); }
pointer_at() { wait_for "$(($1 + 3))" "$(($2 + 8))" FFFFFF; }
capture() { steps+=("${seen[@]}" --capture "$RUNS/$1.ppm"); }

wait_for 210 191 0000AD
for place in 4,4 620,6 190,185 8,456 616,454; do
  x="${place%,*}" y="${place#*,}"
  point "$x" "$y" 0
  pointer_at "$x" "$y"
  capture "point-$x-$y"
done
point 210 56 1
pointer_at 210 56
point 150 116 1
pointer_at 150 116
point 150 116 0
wait_for 575 55 C5C6CE
capture dragged
point 230 226 1
pointer_at 230 226
point 230 226 0
wait_for 180 229 0000AD
capture tapped
for buttons in 1 0 1 0; do point 237 256 "$buttons"; done
wait_for 105 50 0000AD
point 133 143 2
point 133 143 0
wait_for 131 139 FF0000
steps+=("${seen[@]}" --mouse "40,-30,0,0")
pointer_at 213 83
capture moved
"$BUILD/esp386dx-native" --bios "$BUILD/bios.bin" --vga-bios "$BUILD/vgabios.bin" --keyboard de \
  --disk "$RUNS/disk.img" --floppy "$RUNS/driver.img" --boot disk \
  --after-line 'C:\>' --type $'a:install\r' \
  --after 'Driver installed' --type $'win\r' --delay-ms 1000 \
  "${steps[@]}" \
  --run-for 70 --screenshot "$RUNS/final.ppm" > "$RUNS/windows.log" 2>&1 || { tail -n 40 "$RUNS/windows.log"; exit 1; }
"$BUILD/esp386dx-native" --bios "$BUILD/bios.bin" --vga-bios "$BUILD/vgabios.bin" --keyboard de \
  --disk "$RUNS/disk.img" --boot disk \
  --after 'Driver installed' --type $'edit\r' --delay-ms 1000 \
  --after 'Willkommen im MS-DOS-Editor' --key-events 1,-1 \
  --after Unbenannt --point 9000,1000,0 \
  --after Unbenannt --point 9000,1000,1 --after Ausschneiden --point 9000,1000,0 \
  --after Ausschneiden --capture "$RUNS/edit-point.ppm" \
  --after Ausschneiden --key-events 1,-1 \
  --after 'Hilfe  ' --mouse 60,0,0,0 --after-pixel 163,42,000000 --capture "$RUNS/edit-moved.ppm" \
  --run-for 30 --screenshot "$RUNS/final.ppm" > "$RUNS/edit.log" 2>&1 || { tail -n 40 "$RUNS/edit.log"; exit 1; }
echo 'ok   Windows shows the pointer at five points, a drag moves a window'
echo 'ok   Windows takes a double tap and a right click, then a relative move'
echo 'ok   MS-DOS EDIT opens the menu under the point, then takes a relative move'
