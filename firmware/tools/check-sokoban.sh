#!/bin/bash
set -eu
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd -P)"
ROOT="$(dirname "$HERE")"
BUILD="$ROOT/build/native"
GAME="$BUILD/sokoban"
PROOF_SINCE="$(date +%s)"
trap 'python3 "$ROOT/tools/gate-proof.py" check-sokoban $? "$PROOF_SINCE" "$GAME" "$GAME/play.wav"' EXIT
trap 'exit 143' TERM

[ "$#" -eq 0 ] || { echo 'Usage: check-sokoban.sh'; exit 2; }
cd "$ROOT"

LEVEL_ONE=(
  ullluuuLUllDlldddrRRRRRRRRRRurDllllllllllllulldRRRRRRRRRRRRRdR
  RlUllllllluuululldDDuulldddrRRRRRRRRRRuR
  RlDllllllluuulLuuurDDllDDDuulldddrRRRRRRRRRRdR
  UllllllluuuLuuullDDDDDuulldddrRRRRRRRRRRR
  RlllllllluuulLulDDDuulldddrRRRRRRRRRRR
  luR
)
STEPS=()
press() {
  STEPS+=(--at-ms "$1" --key-events "$2" --at-ms "$(($1 + 300))" --key-events "-$2")
}
capture() {
  STEPS+=(--at-ms "$1" --capture "$GAME/$2.ppm")
}
moves() {
  local path="$1" reports="" index usage
  for ((index = 0; index < ${#path}; index++)); do
    case "${path:index:1}" in
      u | U) usage=52 ;;
      d | D) usage=51 ;;
      l | L) usage=50 ;;
      r | R) usage=4F ;;
    esac
    reports+="0000${usage}0000000000*2,0000000000000000,"
  done
  printf '%s' "${reports}0000000000000000*4"
}

STEPS+=(--after-line 'C:\>' --type $'a:\rsokoban\r'
  --after 'ENTER YOUR SYSTEM' --capture "$GAME/system.ppm"
  --after 'ENTER YOUR SYSTEM' --type $'c\r'
  --after 'KEYBOARD' --type $'k\r')
capture 35000 title
press 36000 57
press 44000 28
capture 49000 lobby
press 50000 28
capture 53000 players
press 54000 20
press 54600 18
press 55200 31
press 55800 20
press 58000 28
press 61000 28
capture 65000 floor
press 66000 2
press 68000 30
capture 71000 level
crate=0
for path in "${LEVEL_ONE[@]}"; do
  crate=$((crate + 1))
  STEPS+=(--at-ms 72000 --hid-keyboard "$(moves "$path")" --every-ms 200)
  capture 72000 "crate$crate"
done

install -m 644 "$BUILD/dos/msdos622.img" "$GAME/play-disk.img"
install -m 644 "$GAME/game.img" "$GAME/play-game.img"
rc=0
"$BUILD/esp386dx-native" --bios "$BUILD/bios.bin" --vga-bios "$BUILD/vgabios.bin" \
  --disk "$GAME/play-disk.img" --floppy "$GAME/play-game.img" --boot disk --keyboard de \
  "${STEPS[@]}" --wav "$GAME/play.wav" --sound-trace "$GAME/play.csv" --run-for 222 --screenshot "$GAME/level-two.ppm" \
  > "$GAME/play.log" 2>&1 || rc=$?
sed -n '/^RUN completed/,$p' "$GAME/play.log"
[ "$rc" -eq 0 ]
grep -q '^RUN completed:  (222.0' "$GAME/play.log"
grep -q '^Frame: BIOS_mode=01 colours=2 ' "$GAME/play.log"
grep -q '^Frame: BIOS_mode=04 colours=4 palette=000000,52ffff,ff55ff,ffffff$' "$GAME/play.log"
grep -Eq '^Speaker: active_samples=[1-9][0-9]* divisor_changes=[1-9][0-9]* ' "$GAME/play.log"
python3 "$ROOT/native/sokoban-sound.py" "$GAME/play.wav" 66 230
python3 -I "$ROOT/native/claims.py" "$ROOT/native/sokoban.claims" "$GAME" "$BUILD/read-text"
