#!/bin/bash
set -eu
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd -P)"
ROOT="$(dirname "$HERE")"
BUILD="$ROOT/build/native"
PROOF_SINCE="$(date +%s)"
trap 'python3 "$ROOT/tools/gate-proof.py" check-cdrom $? "$PROOF_SINCE" "$BUILD/cdrom" "$BUILD/dos-cdrom"' EXIT

[ "$#" -eq 0 ] || { echo 'Usage: check-cdrom.sh'; exit 2; }
cd "$ROOT"
mkdir -p build
if ! cmake --workflow --preset native > "$ROOT/build/native-cdrom.log" 2>&1; then
  tail -n 20 "$ROOT/build/native-cdrom.log"
  exit 1
fi
cp "$BUILD/freedos-cdrom.img" "$BUILD/cdrom/guest.img"
rc=0
"$BUILD/esp386dx-native" \
  --bios "$BUILD/bios.bin" --vga-bios "$BUILD/vgabios.bin" \
  --disk "$BUILD/cdrom/guest.img" --cdrom "$BUILD/cdrom/first.iso" \
  --after Turkish --type $'\r' \
  --key-after 'No  - Return to DOS' --scan-codes 108,28 \
  --after 'C:\>' --type $'cls\rdir d:\r' \
  --after ALPHA --capture "$BUILD/cdrom/first.ppm" \
  --after ALPHA --type $'echo FIRST_DONE\r' --delay-ms 1000 \
  --after FIRST_DONE --change-cdrom "$BUILD/cdrom/second.iso" \
  --after FIRST_DONE --type $'cls\rdir d:\r' \
  --after 'bytes free' --capture "$BUILD/cdrom/immediate.ppm" \
  --after 'bytes free' --type $'echo IMMEDIATE_DONE\r' \
  --after IMMEDIATE_DONE --type $'cls\rdir d:\r' --delay-ms 2000 \
  --after BRAVO --type $'echo SECOND_DONE\r' --delay-ms 1000 \
  --expect SECOND_DONE --absent ALPHA --timeout 90 \
  --screenshot "$BUILD/cdrom/second.ppm" > "$BUILD/cdrom/guest.log" 2>&1 || rc=$?
sed -n '/^Guest text screen:/,$p' "$BUILD/cdrom/guest.log" > "$BUILD/cdrom/screens.txt"
cat "$BUILD/cdrom/screens.txt"
[ "$rc" -eq 0 ] || exit "$rc"
cp "$BUILD/cdrom/second.ppm.txt" "$BUILD/cdrom/second.txt"
cp "$BUILD/cdrom/immediate.ppm.txt" "$BUILD/cdrom/immediate.txt"
grep -Eq '^ALPHA +TXT' "$BUILD/cdrom/guest.log"
grep -Eo '^(ALPHA|BRAVO) +TXT' "$BUILD/cdrom/immediate.txt" | sed 's/ .*/ listed by the DIR right after the change/'
grep -Eq '^BRAVO +TXT' "$BUILD/cdrom/second.txt"
grep -qx 'SECOND_DONE' "$BUILD/cdrom/second.txt"
if grep -q 'ALPHA' "$BUILD/cdrom/second.txt" ||
   grep -Eiq 'error|abort|fail|not ready|not found|invalid drive' "$BUILD/cdrom/screens.txt"; then
  exit 1
fi
cmake --build --preset native --target dos-media-status
if grep -qx 1 "$BUILD/dos-media.present"; then
  cmake --build --preset native --target dos-image dos-cdrom-media
  MSDOS="$BUILD/dos-cdrom"
  cp "$BUILD/dos/msdos622.img" "$MSDOS/guest.img"
  rc=0
  "$BUILD/esp386dx-native" --bios "$BUILD/bios.bin" --vga-bios "$BUILD/vgabios.bin" \
    --boot disk --disk "$MSDOS/guest.img" --floppy "$MSDOS/driver.img" --keyboard de \
    --after 'MODE Codeseite Ausw' --capture "$MSDOS/startup.ppm" \
    --after-line 'C:\>' --type $'copy a:\\udvd2.sys c:\\dos\\udvd2.sys\recho DEVICE=C:\\DOS\\UDVD2.SYS /D:MSCD001 /UX>>C:\\CONFIG.SYS\recho DRIVER_READY\r' \
    --expect-line DRIVER_READY --timeout 90 --screenshot "$MSDOS/config.ppm" \
    > "$MSDOS/config.log" 2>&1 || rc=$?
  sed -n '/^Guest text screen:/,$p' "$MSDOS/config.log"
  [ "$rc" -eq 0 ] || exit "$rc"
  rc=0
  "$BUILD/esp386dx-native" --bios "$BUILD/bios.bin" --vga-bios "$BUILD/vgabios.bin" \
    --disk "$MSDOS/guest.img" --cdrom "$BUILD/cdrom/first.iso" --keyboard de \
    --after 'MODE Codeseite Ausw' --capture "$MSDOS/boot.ppm" \
    --after-line 'C:\>' --type $'mscdex /d:MSCD001 /l:d\r' \
    --after 'Laufwerk D: = Treiber' --type $'cls\rdir d:\r' \
    --after ALPHA --capture "$MSDOS/first.ppm" \
    --after ALPHA --type $'echo CD_FIRST\r' --delay-ms 1000 \
    --after CD_FIRST --change-cdrom "$BUILD/cdrom/second.iso" \
    --after CD_FIRST --type $'cls\rdir d:\r' \
    --after 'Byte frei' --capture "$MSDOS/immediate.ppm" \
    --after 'Byte frei' --type $'echo CD_IMMEDIATE\r' \
    --after CD_IMMEDIATE --type $'cls\rdir d:\r' --delay-ms 8000 \
    --after BRAVO --type $'echo MSDOS_CD_OK\r' --delay-ms 1000 \
    --expect-line MSDOS_CD_OK --absent ALPHA --timeout 120 --screenshot "$MSDOS/second.ppm" \
    > "$MSDOS/change.log" 2>&1 || rc=$?
  sed -n '/^Guest text screen:/,$p' "$MSDOS/change.log" > "$MSDOS/screens.txt"
  cat "$MSDOS/screens.txt"
  [ "$rc" -eq 0 ] || exit "$rc"
  cp "$MSDOS/second.ppm.txt" "$MSDOS/second.txt"
  cp "$MSDOS/immediate.ppm.txt" "$MSDOS/immediate.txt"
  grep -Eq '^ALPHA +TXT' "$MSDOS/change.log"
  grep -Eq '^BRAVO +TXT' "$MSDOS/immediate.txt"
  if grep -q ALPHA "$MSDOS/immediate.txt"; then exit 1; fi
  echo 'MS-DOS immediate DIR: BRAVO, no ALPHA'
  grep -Eq '^BRAVO +TXT' "$MSDOS/second.txt"
  grep -qx MSDOS_CD_OK "$MSDOS/second.txt"
  if grep -q ALPHA "$MSDOS/second.txt" || grep -Eiq 'error|not ready|Fehler|nicht bereit|Abbrechen|Wiederholen' "$MSDOS/screens.txt"; then
    exit 1
  fi
  echo 'MS-DOS MSCDEX disc change passed'
else
  echo 'MS-DOS MSCDEX case skipped: local media absent'
fi
