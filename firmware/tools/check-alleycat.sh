#!/bin/bash
set -eu
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd -P)"
ROOT="$(dirname "$HERE")"
BUILD="$ROOT/build/native"
CAT="$BUILD/alleycat"
PROOF_SINCE="$(date +%s)"
trap 'python3 "$ROOT/tools/gate-proof.py" check-alleycat $? "$PROOF_SINCE" "$CAT" "$CAT/play.wav"' EXIT

[ "$#" -eq 0 ] || { echo 'Usage: check-alleycat.sh'; exit 2; }
cd "$ROOT"
mkdir -p build
if ! cmake --workflow --preset native > build/alleycat-build.log 2>&1; then
  tail -n 25 build/alleycat-build.log
  exit 1
fi
cmake --build --preset native --target dos-image alleycat-media
BOOT=(--bios "$BUILD/bios.bin" --vga-bios "$BUILD/vgabios.bin" --floppy "$CAT/game.img" --boot disk --keyboard de)
START=(
  --after 'MODE Codeseite Ausw' --capture "$CAT/boot.ppm"
  --after-line 'C:\>' --type $'copy a:\\cat.exe c:\\cat.exe\rcat\r'
  --at-ms 25000 --capture "$CAT/title.ppm"
  --at-ms 27000 --key-events '57,-57'
  --at-ms 29000 --type n
  --at-ms 31000 --type k
  --at-ms 33000 --capture "$CAT/instructions.ppm"
  --at-ms 35000 --key-events '57,-57'
  --at-ms 37000 --capture "$CAT/started.ppm"
)
run_game() {
  local name="$1"
  shift
  cp "$BUILD/dos/msdos622.img" "$CAT/$name.img"
  local rc=0
  "$BUILD/esp386dx-native" "${BOOT[@]}" --disk "$CAT/$name.img" "${START[@]}" "$@" \
    > "$CAT/$name.log" 2>&1 || rc=$?
  sed -n '/^Guest text screen:/,$p' "$CAT/$name.log"
  [ "$rc" -eq 0 ] || return "$rc"
}
run_game play --wav "$CAT/play.wav" --sound-trace "$CAT/play-audio.csv" \
  --at-ms 38000 --key-events 106 --at-ms 39500 --key-events -106 \
  --at-ms 40000 --capture "$CAT/right.ppm" \
  --at-ms 41000 --key-events 105 --at-ms 42500 --key-events -105 \
  --at-ms 43000 --capture "$CAT/left.ppm" \
  --at-ms 45000 --key-events 103 --at-ms 47000 --key-events -103 \
  --at-ms 48000 --capture "$CAT/jump.ppm" \
  --at-ms 90000 --capture "$CAT/soak-90.ppm" \
  --at-ms 180000 --capture "$CAT/soak-180.ppm" \
  --at-ms 240000 --key-events 29,50,-50,-29 \
  --at-ms 242000 --capture "$CAT/return.ppm" \
  --at-ms 244000 --type n --at-ms 246000 --type k \
  --at-ms 248000 --key-events 57,-57 --at-ms 250000 --capture "$CAT/after-soak.ppm" \
  --run-for 252 --screenshot "$CAT/final.ppm"
grep -q '^RUN completed:  (252.000' "$CAT/play.log"
grep -Eq '^Speaker: active_samples=[1-9][0-9]* divisor_changes=[1-9][0-9]* mode=3' "$CAT/play.log"
grep -q '^Frame: BIOS_mode=04 colours=4' "$CAT/play.log"
python3 "$ROOT/native/check-audio.py" "$CAT/play.wav" "$CAT/play-audio.csv"
(cd "$CAT" && shasum -a 256 -c "$ROOT/native/alleycat.sha256")
