#!/bin/bash
set -eu
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd -P)"
ROOT="$(dirname "$HERE")"
BUILD="$ROOT/build/native"
CAT="$BUILD/alleycat"
PROOF_SINCE="$(date +%s)"
trap 'python3 "$ROOT/tools/gate-proof.py" check-alleycat $? "$PROOF_SINCE" "$CAT" "$CAT/play.wav"' EXIT
trap 'exit 143' TERM

[ "$#" -eq 0 ] || { echo 'Usage: check-alleycat.sh'; exit 2; }
cd "$ROOT"
title_exit_divisor=1627
START=(
  --after 'MODE Codeseite Ausw' --capture "$CAT/boot.ppm"
  --after-line 'C:\>' --type $'copy a:\\cat.exe c:\\cat.exe\rcat\r'
  --after-tone 3255 --capture "$CAT/title.ppm"
  --after-tone "$title_exit_divisor" --key-events '57,-57'
  --after-pixel '348,52,a800a8' --type n
  --after-pixel '190,166,a800a8' --type k
  --after-pixel '401,373,a800a8' --capture "$CAT/instructions.ppm"
  --after-pixel '232,374,a800a8' --key-events '57,-57'
  --after-pixel '56,408,000000' --capture "$CAT/started.ppm"
)
install -m 644 "$BUILD/dos/msdos622.img" "$CAT/play.img"
install -m 644 "$CAT/game.img" "$CAT/play-game.img"
rc=0
"$BUILD/esp386dx-native" --bios "$BUILD/bios.bin" --vga-bios "$BUILD/vgabios.bin" \
  --floppy "$CAT/play-game.img" --boot disk --keyboard de --disk "$CAT/play.img" "${START[@]}" \
  --wav "$CAT/play.wav" --sound-trace "$CAT/play-audio.csv" \
  --after-pixel 56,408,000000 --key-events 106 --delay-ms 0 \
  --after-pixel 304,408,000000 --capture "$CAT/right.ppm" \
  --after-pixel 304,408,000000 --key-events -106,105 --delay-ms 0 \
  --after-pixel 176,408,000000 --capture "$CAT/left.ppm" \
  --after-pixel 176,408,000000 --key-events -105,103 --delay-ms 0 \
  --after-pixel 178,356,000000 --capture "$CAT/jump.ppm" \
  --after-pixel 178,356,000000 --key-events -103 --delay-ms 0 \
  --after-pixel 378,412,a8a8a8 --capture "$CAT/dog.ppm" \
  --after-pixel 120,410,000000 --capture "$CAT/final.ppm" \
  --run-for 90 --screenshot "$CAT/end.ppm" > "$CAT/play.log" 2>&1 || rc=$?
sed -n '/^Guest text screen:/,$p' "$CAT/play.log"
[ "$rc" -eq 0 ] || exit "$rc"
grep -q '^RUN completed:  (90.000' "$CAT/play.log"
grep -Eq '^Speaker: active_samples=[1-9][0-9]* divisor_changes=[1-9][0-9]* mode=3' "$CAT/play.log"
grep -q '^Frame: BIOS_mode=04 colours=4' "$CAT/play.log"
python3 "$ROOT/native/check-audio.py" "$CAT/play.wav" "$CAT/play-audio.csv" "$title_exit_divisor"
install -m 644 "$CAT/play.img" "$CAT/restart.img"
MACHINE=(--bios "$BUILD/bios.bin" --vga-bios "$BUILD/vgabios.bin" --disk "$CAT/restart.img" --keyboard de)
rc=0
"$BUILD/esp386dx-native" "${MACHINE[@]}" \
  --after 'MODE Codeseite Ausw' --capture "$CAT/restart-setup-boot.ppm" \
  --after-line 'C:\>' --type $'echo DEVICE=C:\\DOS\\EMM386.EXE NOEMS>>C:\\CONFIG.SYS\recho CONFIGURED\r' \
  --expect-line CONFIGURED --timeout 90 --screenshot "$CAT/restart-setup.ppm" > "$CAT/restart-setup.log" 2>&1 || rc=$?
[ "$rc" -eq 0 ] || { sed -n '/^Guest text screen:/,$p' "$CAT/restart-setup.log"; exit "$rc"; }
"$BUILD/esp386dx-native" "${MACHINE[@]}" --wav "$CAT/restart.wav" --sound-trace "$CAT/restart.csv" \
  --after 'MODE Codeseite Ausw' --capture "$CAT/restart-boot.ppm" \
  --after-line 'C:\>' --type $'cat\r' \
  --after-tone 3255 --capture "$CAT/restart-title.ppm" \
  --after-tone 3255 --key-events 29,56,83 \
  --after 'Starten von MS-DOS' --capture "$CAT/restarted.ppm" \
  --expect 'MODE Codeseite Ausw' --timeout 90 --screenshot "$CAT/restart-end.ppm" > "$CAT/restart.log" 2>&1 || rc=$?
sed -n '/^Guest text screen:/,$p' "$CAT/restart.log"
[ "$rc" -eq 0 ] || exit "$rc"
grep -Eq '^Guest CPU: .* VM_seen=1$' "$CAT/restart.log"
python3 -I "$ROOT/native/claims.py" "$ROOT/native/alleycat.claims" "$CAT" "$BUILD/read-text"
