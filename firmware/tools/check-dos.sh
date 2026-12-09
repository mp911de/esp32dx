#!/bin/bash
set -eu
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd -P)"
ROOT="$(dirname "$HERE")"
BUILD="$ROOT/build/native"
DOS="$BUILD/dos"
PROOF_SINCE="$(date +%s)"
trap 'python3 "$ROOT/tools/gate-proof.py" check-dos $? "$PROOF_SINCE" "$DOS"' EXIT

[ "$#" -eq 0 ] || { echo 'Usage: check-dos.sh'; exit 2; }
cd "$ROOT"
mkdir -p build
if ! cmake --workflow --preset native > build/dos-build.log 2>&1; then
  tail -n 25 build/dos-build.log
  exit 1
fi
cmake --build --preset native --target dos-image
grep -q 'MATCH: MS-DOS 6.22 ist nun auf Ihrem Computer installiert.' "$DOS/setup.log"
cp "$DOS/msdos622.img" "$DOS/default-run.img"
rc=0
"$BUILD/esp386dx-native" --bios "$BUILD/bios.bin" --vga-bios "$BUILD/vgabios.bin" \
  --disk "$DOS/default-run.img" --keyboard de \
  --after 'MODE Codeseite Ausw' --capture "$DOS/startup.ppm" \
  --after-line 'C:\>' --capture "$DOS/boot.ppm" \
  --after-line 'C:\>' --type $'cls\rtype c:\\config.sys\recho CONFIG_OK\r' \
  --after CONFIG_OK --capture "$DOS/config.ppm" \
  --after CONFIG_OK --type $'cls\rtype c:\\autoexec.bat\recho AUTOEXEC_OK\r' \
  --after AUTOEXEC_OK --capture "$DOS/autoexec.ppm" \
  --after AUTOEXEC_OK --type $'cls\rver\r' \
  --after 'MS-DOS Version 6.22' --capture "$DOS/ver.ppm" \
  --after 'MS-DOS Version 6.22' --type $'cls\rchkdsk c:\r' \
  --after 'Byte frei' --type $'if not errorlevel 1 echo CHKDSK_OK\r' \
  --after CHKDSK_OK --capture "$DOS/chkdsk.ppm" \
  --after CHKDSK_OK --type $'cls\rscandisk c: /checkonly /nosummary\r' \
  --after-line 'C:\>' --type $'if not errorlevel 1 echo SCANDISK_OK\r' --delay-ms 15000 \
  --after SCANDISK_OK --capture "$DOS/scandisk.ppm" \
  --after SCANDISK_OK --type $'cls\rmem\r' \
  --after 'Insg. unter 1 MB' --capture "$DOS/mem.ppm" \
  --after 'Insg. unter 1 MB' --type $'echo KEYBOARD=yz\\:-\recho DOS_CHECKED\r' --delay-ms 1000 \
  --expect-line DOS_CHECKED --timeout 180 --screenshot "$DOS/default.ppm" \
  > "$DOS/default.log" 2>&1 || rc=$?
sed -n '/^Guest text screen:/,$p' "$DOS/default.log"
[ "$rc" -eq 0 ] || exit "$rc"
grep -qx 'CHKDSK_OK' "$DOS/default.log"
grep -qx 'SCANDISK_OK' "$DOS/default.log"
grep -Fqx 'KEYBOARD=yz\:-' "$DOS/default.log"
grep -qx DOS_CHECKED "$DOS/default.log"
grep -Fqx 'DEVICE=C:\DOS\HIMEM.SYS' "$DOS/default.log"
grep -Fqx 'DOS=HIGH' "$DOS/default.log"
cp "$DOS/msdos622.img" "$DOS/memory-run.img"
rc=0
"$BUILD/esp386dx-native" --bios "$BUILD/bios.bin" --vga-bios "$BUILD/vgabios.bin" \
  --disk "$DOS/memory-run.img" --keyboard de \
  --after 'MODE Codeseite Ausw' --capture "$DOS/memory-startup.ppm" \
  --after-line 'C:\>' --type $'echo DEVICE=C:\\DOS\\EMM386.EXE NOEMS>>C:\\CONFIG.SYS\recho CONFIGURED\r' \
  --expect-line CONFIGURED --timeout 90 --screenshot "$DOS/memory-config.ppm" \
  > "$DOS/memory-config.log" 2>&1 || rc=$?
sed -n '/^Guest text screen:/,$p' "$DOS/memory-config.log"
[ "$rc" -eq 0 ] || exit "$rc"
grep -qx CONFIGURED "$DOS/memory-config.log"
rc=0
"$BUILD/esp386dx-native" --bios "$BUILD/bios.bin" --vga-bios "$BUILD/vgabios.bin" \
  --disk "$DOS/memory-run.img" --keyboard de \
  --after 'MODE Codeseite Ausw' --capture "$DOS/memory-startup.ppm" \
  --after-line 'C:\>' --capture "$DOS/memory-boot.ppm" \
  --after-line 'C:\>' --type $'cls\rmem /c\r' \
  --after 'High Memory Area' --capture "$DOS/modules.ppm" \
  --after 'High Memory Area' --type $'echo MEMORY_OK\r' --delay-ms 1000 \
  --expect-line MEMORY_OK --timeout 180 --screenshot "$DOS/final.ppm" \
  > "$DOS/memory.log" 2>&1 || rc=$?
sed -n '/^Guest text screen:/,$p' "$DOS/memory.log"
[ "$rc" -eq 0 ] || exit "$rc"
grep -Eq '^ +HIMEM +[0-9]' "$DOS/memory.log"
grep -Eq '^ +EMM386 +[0-9]' "$DOS/memory.log"
grep -qx MEMORY_OK "$DOS/memory.log"
grep -Eq '^Guest CPU: .* VM_seen=1$' "$DOS/memory.log"
