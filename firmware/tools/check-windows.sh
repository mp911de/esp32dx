#!/bin/bash
set -eu
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd -P)"
ROOT="$(dirname "$HERE")"
PROOF_SINCE="$(date +%s)"
trap 'python3 "$ROOT/tools/gate-proof.py" check-windows $? "$PROOF_SINCE" "$ROOT/build/native/windows"' EXIT
[ "$#" -eq 0 ] || { echo 'Usage: check-windows.sh'; exit 2; }
cd "$ROOT"
mkdir -p build
if ! cmake --workflow --preset native > build/windows-build.log 2>&1; then
  tail -n 25 build/windows-build.log
  exit 1
fi
cmake --build --preset native --target windows-image windows-probe-media
B="$ROOT/build/native"
W="$B/windows"
cp "$B/dos/msdos622.img" "$W/floppy-test.img"
"$B/esp386dx-native" --bios "$B/bios.bin" --vga-bios "$B/vgabios.bin" --disk "$W/floppy-test.img" --keyboard de \
 --after 'MODE Codeseite Ausw' --capture "$W/floppy-startup.ppm" \
 --after-line 'C:\>' --change-floppy "$W/probe-floppy.img" \
 --after-line 'C:\>' --type $'copy a:\\floppy.com c:\\floppy.com\rc:\\floppy.com\r' \
 --after-line CHANGE_NOW --change-floppy "$W/disk1.img" \
 --after-line CHANGE_NOW --type $'\r' \
 --expect-line BIOS_FLOPPY_OK --timeout 90 --screenshot "$W/floppy-bios.ppm" \
 > "$W/floppy-bios.log" 2>&1 || { tail -n 30 "$W/floppy-bios.log"; exit 1; }
grep '^MATCH:' "$W/floppy-bios.log"
cp "$W/wfw311.img" "$W/play.img"
"$B/esp386dx-native" --bios "$B/bios.bin" --vga-bios "$B/vgabios.bin" --disk "$W/play.img" --keyboard de \
 --after 'MODE Codeseite Ausw' --capture "$W/startup.ppm" \
 --after-line 'C:\>' --type $'win\r' \
 --at-ms 22000 --capture "$W/logo.ppm" \
 --at-ms 32000 --key-events 42,62,-62,-42 \
 --at-ms 36000 --capture "$W/program-manager.ppm" \
 --at-ms 37000 --mouse 20,0,0,0 \
 --at-ms 38000 --capture "$W/mouse-moved.ppm" \
 --at-ms 38500 --mouse -122,-68,0,0 \
 --at-ms 39000 --mouse -14,-12,0,0 \
 --at-ms 39500 --capture "$W/mouse-target.ppm" \
 --at-ms 40000 --mouse 0,0,0,1 \
 --at-ms 40300 --mouse 0,0,0,0 \
 --at-ms 41000 --capture "$W/mouse-menu.ppm" \
 --at-ms 42000 --key-events 1,-1 \
 --at-ms 44000 --key-events 56,35,-35,-56 \
 --at-ms 46000 --key-events 103,-103 \
 --at-ms 47000 --key-events 28,-28 \
 --at-ms 49000 --capture "$W/about.ppm" \
 --at-ms 50000 --key-events 28,-28 \
 --at-ms 52000 --key-events 56,32,-32,-56,30,-30 \
 --at-ms 54000 --type $'control\r' \
 --at-ms 76000 --capture "$W/control-panel.ppm" \
 --at-ms 78000 --mouse 123,20,0,0 \
 --at-ms 80000 --mouse 0,0,0,1 \
 --at-ms 80100 --mouse 0,0,0,0 \
 --at-ms 80200 --mouse 0,0,0,1 \
 --at-ms 80300 --mouse 0,0,0,0 \
 --at-ms 84000 --capture "$W/enhanced.ppm" \
 --at-ms 86000 --key-events 56,62,-62,-56 \
 --at-ms 88000 --key-events 56,62,-62,-56 \
 --at-ms 95000 --key-events 56,32,-32,-56,30,-30 \
 --at-ms 97000 --type $'notepad\r' \
 --at-ms 108000 --capture "$W/notepad.ppm" \
 --at-ms 110000 --key-events 56,15,-15,-56 \
 --at-ms 113000 --key-events 56,32,-32,-56,30,-30 \
 --at-ms 115000 --type $'pbrush\r' \
 --at-ms 130000 --capture "$W/paintbrush.ppm" \
 --at-ms 132000 --key-events 56,15,-15,-56 \
 --at-ms 135000 --key-events 56,32,-32,-56,30,-30 \
 --at-ms 137000 --type $'command\r' \
 --at-ms 150000 --capture "$W/dos-box.ppm" \
 --at-ms 152000 --type $'dir c:\\windows\\win.com\recho DOSBOX_OK\r' \
 --at-ms 166000 --capture "$W/dos-dir.ppm" \
 --at-ms 168000 --type $'exit\r' \
 --at-ms 180000 --capture "$W/after-dos.ppm" \
 --at-ms 182000 --key-events 56,32,-32,-56,30,-30 \
 --at-ms 184000 --type $'sol\r' \
 --at-ms 200000 --capture "$W/solitaire.ppm" \
 --at-ms 202000 --key-events 56,15,-15,-56 \
 --at-ms 204000 --key-events 56,32,-32,-56,30,-30 \
 --at-ms 206000 --type $'clock\r' \
 --at-ms 220000 --capture "$W/clock-220.ppm" \
 --at-ms 500000 --capture "$W/soak-500.ppm" \
 --at-ms 820000 --capture "$W/soak-820.ppm" \
 --at-ms 822000 --key-events 56,18,-18,-56 \
 --at-ms 826000 --capture "$W/after-soak.ppm" \
 --at-ms 827000 --key-events 1,-1 \
 --at-ms 828000 --key-events 56,15,-15,-56 \
 --at-ms 830000 --key-events 56,62,-62,-56 \
 --at-ms 832000 --capture "$W/exit.ppm" \
 --at-ms 834000 --key-events 28,-28 \
 --after-line 'C:\>' --type $'cls\rchkdsk c:\r' --delay-ms 3000 \
 --after 'Byte frei' --capture "$W/chkdsk.ppm" \
 --after 'Byte frei' --type $'if not errorlevel 1 echo WINDOWS_CHKDSK_OK\r' \
 --expect-line WINDOWS_CHKDSK_OK --timeout 900 --screenshot "$W/final.ppm" \
 > "$W/play.log" 2>&1 || { tail -n 40 "$W/play.log"; exit 1; }
grep -qx DOSBOX_OK "$W/play.log"
grep -q '^MATCH: WINDOWS_INSTALLED' "$W/install.log"
sed -n '/^Guest text screen:/,$p' "$W/play.log"
(cd "$W" && shasum -a 256 -c "$ROOT/native/windows-frames.sha256")
if cmp -s "$W/clock-220.ppm" "$W/soak-820.ppm"; then exit 1; fi
echo 'Guest clock advanced: clock-220.ppm and soak-820.ppm match timed references'
echo '386 enhanced mode: verified by enhanced.ppm'
