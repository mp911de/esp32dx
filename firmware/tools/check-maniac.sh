#!/bin/bash
set -eu
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd -P)"
ROOT="$(dirname "$HERE")"
BUILD="$ROOT/build/native"
GAME="$BUILD/maniac"
PROOF_SINCE="$(date +%s)"
trap 'python3 "$ROOT/tools/gate-proof.py" check-maniac $? "$PROOF_SINCE" "$GAME"' EXIT
trap 'exit 143' TERM

[ "$#" -eq 0 ] || { echo 'Usage: check-maniac.sh'; exit 2; }
cd "$ROOT"
rm -f "$GAME"/*.ppm "$GAME"/*.wav

CLICK='010000*3,000000'
CORNER='008181*8'
install -m 644 "$GAME/game.img" "$GAME/play-disk.img"
rc=0
"$BUILD/esp386dx-native" --bios "$BUILD/bios.bin" --vga-bios "$BUILD/vgabios.bin" \
  --disk "$GAME/play-disk.img" --boot disk --keyboard de --wav "$GAME/play.wav" --sound-trace "$GAME/play.csv" \
  --after-line 'C:\>' --type $'cd maniac\rmaniac\r' \
  --after-pixel 40,72,0000a8 --capture "$GAME/title.ppm" \
  --at-ms 14000 --key-events 42,50,-50,-42 \
  --at-ms 14300 --capture "$GAME/mouse-on.ppm" \
  --at-ms 14500 --hid-mouse "$CORNER" --every-ms 20 \
  --at-ms 15000 --hid-mouse '000200*151,000002*284' --every-ms 20 \
  --at-ms 24900 --capture "$GAME/pointer.ppm" \
  --at-ms 25000 --hid-mouse "$CLICK" --every-ms 40 \
  --at-ms 25600 --hid-mouse '000200*84' --every-ms 20 \
  --at-ms 27500 --hid-mouse "$CLICK" --every-ms 40 \
  --at-ms 28000 --capture "$GAME/kids.ppm" \
  --at-ms 28100 --hid-mouse '000200*274,0000fe*118' --every-ms 20 \
  --at-ms 38100 --hid-mouse "$CLICK" --every-ms 40 \
  --at-ms 60000 --capture "$GAME/intro.ppm" \
  --at-ms 135000 --capture "$GAME/mansion.ppm" \
  --at-ms 135100 --hid-mouse "$CORNER" --every-ms 20 \
  --at-ms 136000 --hid-mouse '000200*129,000002*414' --every-ms 20 \
  --at-ms 148100 --hid-mouse "$CLICK" --every-ms 40 \
  --at-ms 148400 --capture "$GAME/verb.ppm" \
  --at-ms 148500 --hid-mouse '00fe00*93,0000fe*168' --every-ms 20 \
  --at-ms 154100 --hid-mouse "$CLICK" --every-ms 40 \
  --at-ms 154500 --capture "$GAME/object.ppm" \
  --at-ms 155000 --hid-mouse "$CLICK" --every-ms 40 \
  --at-ms 160000 --capture "$GAME/read.ppm" \
  --at-ms 162000 --hid-mouse "$CORNER" --every-ms 20 \
  --at-ms 163000 --hid-mouse '000002*325' --every-ms 20 \
  --at-ms 170000 --hid-mouse "$CLICK" --every-ms 40 \
  --after-pixel 56,240,a80000 --capture "$GAME/room.ppm" \
  --at-ms 0 --hid-mouse '000200*150,0000fe*35' --every-ms 20 \
  --at-ms 0 --hid-mouse "$CLICK" --every-ms 40 \
  --after-pixel 386,180,ff5757 --capture "$GAME/walking.ppm" \
  --run-for 180 --screenshot "$GAME/end.ppm" > "$GAME/play.log" 2>&1 || rc=$?
rm -f "$GAME/play-disk.img"
sed -n '/^RUN completed/,$p' "$GAME/play.log"
[ "$rc" -eq 0 ]
grep -q '^RUN completed:  (180.0' "$GAME/play.log"
grep -q '^Frame: BIOS_mode=0d colours=15 ' "$GAME/play.log"
grep -Eq '^Speaker: active_samples=[1-9][0-9]* divisor_changes=[1-9][0-9]* ' "$GAME/play.log"
python3 -I "$ROOT/native/claims.py" "$ROOT/native/maniac.claims" "$GAME" "$BUILD/read-text"
