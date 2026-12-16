#!/bin/bash
set -eu
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd -P)"
ROOT="$(dirname "$HERE")"
BUILD="$ROOT/build/native"
GAME="$BUILD/monkey"
PROOF_SINCE="$(date +%s)"
trap 'python3 "$ROOT/tools/gate-proof.py" check-monkey $? "$PROOF_SINCE" "$GAME"' EXIT
trap 'exit 143' TERM

[ "$#" -eq 0 ] || { echo 'Usage: check-monkey.sh'; exit 2; }
cd "$ROOT"
rm -f "$GAME"/*.ppm "$GAME"/*.wav

for mode in 16mhz 25mhz 33mhz 40mhz; do
  install -m 644 "$GAME/game.img" "$GAME/play-$mode.img"
  "$BUILD/esp386dx-native" --bios "$BUILD/bios.bin" --vga-bios "$BUILD/vgabios.bin" \
    --disk "$GAME/play-$mode.img" --boot disk --keyboard de --speed "$mode" \
    --after-line 'C:\>' --type $'cd monkey\rmonkey v mo a\r' \
    --after-pixel '407,247,57ffff' --capture "$GAME/$mode-wait.ppm" \
    --after-pixel '457,253,57ffff' --capture "$GAME/$mode-begin.ppm" \
    --after-pixel '589,255,57ffff' --capture "$GAME/$mode-quiz.ppm" \
    --after-pixel '589,247,57ffff' --capture "$GAME/$mode-enter.ppm" \
    --after-pixel '589,247,57ffff' --key-events '28,-28' --delay-ms 2350 \
    --after-pixel '421,343,00a8a8' --capture "$GAME/$mode-question.ppm" \
    --wav "$GAME/$mode.wav" --sound-trace "$GAME/$mode.csv" --run-for 42 --screenshot "$GAME/$mode-end.ppm" > "$GAME/$mode.log" 2>&1
  grep -q '^RUN completed:  (42.0' "$GAME/$mode.log"
  grep -B1 "^Screenshot: .*/$mode-question.ppm$" "$GAME/$mode.log" | grep -q '^Frame: BIOS_mode=0d '
done
python3 -I "$ROOT/native/claims.py" "$ROOT/native/monkey.claims" "$GAME" "$BUILD/read-text"
