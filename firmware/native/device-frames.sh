#!/bin/bash
set -eu
[ "$#" -eq 1 ] || { echo 'Usage: device-frames.sh NATIVE_BUILD'; exit 2; }
B="$1"
D="$B/device"
mkdir -p "$D"
ROMS=(--bios "$B/bios.bin" --vga-bios "$B/vgabios.bin" --keyboard de)
native() {
  local name="$1"
  shift
  "$B/esp386dx-native" "${ROMS[@]}" "$@" > "$D/$name.log" 2>&1 || { tail -n 30 "$D/$name.log"; exit 1; }
}
install -m 644 "$B/alleycat/game.img" "$D/game.img"
dd if=/dev/zero of="$D/blank.img" bs=1048576 count=64 2> /dev/null
native no-boot --disk "$D/blank.img" --at-ms 8000 --capture "$D/no-boot.ppm" --run-for 9 --screenshot "$D/no-boot-final.ppm"
native bios-stuck --floppy "$D/game.img" --at-ms 8000 --capture "$D/bios-stuck.ppm" --run-for 9 --screenshot "$D/bios-stuck-final.ppm"
install -m 644 "$B/baseline/baseline.img" "$D/dos.img"
native dos-error --disk "$D/dos.img" \
  --after-line 'C:\>' --type $'nichtda\r' \
  --at-ms 20000 --capture "$D/dos-unknown.ppm" \
  --at-ms 21000 --type $'dir a:\r' \
  --at-ms 26000 --capture "$D/dos-not-ready.ppm" \
  --run-for 27 --screenshot "$D/dos-error-final.ppm"
install -m 644 "$B/dos/msdos622.img" "$D/alleycat.img"
native alleycat --disk "$D/alleycat.img" --floppy "$D/game.img" --boot disk \
  --after-line 'C:\>' --type $'copy a:\\cat.exe c:\\cat.exe\rcat\r' \
  --at-ms 27000 --key-events 57,-57 \
  --at-ms 28500 --capture "$D/alleycat-question.ppm" \
  --at-ms 29000 --type n \
  --at-ms 30500 --capture "$D/alleycat-skill.ppm" \
  --run-for 31 --screenshot "$D/alleycat-final.ppm"
install -m 644 "$B/baseline/baseline.img" "$D/windows.img"
native windows --disk "$D/windows.img" --network peer --slice-us 512 \
  --after-line 'C:\>' --type $'win\r' \
  --at-ms 44000 --capture "$D/windows-desktop.ppm" \
  --at-ms 45000 --key-events 42,62,-62,-42 \
  --at-ms 48000 --capture "$D/windows-tiled.ppm" \
  --at-ms 49000 --key-events 56,32,-32,-56,30,-30 \
  --at-ms 50500 --capture "$D/windows-run.ppm" \
  --at-ms 51000 --type $'nichtda\r' \
  --at-ms 55000 --capture "$D/windows-error.ppm" \
  --at-ms 56000 --key-events 28,-28 \
  --at-ms 58000 --key-events 1,-1 \
  --at-ms 60000 --key-events 56,62,-62,-56 \
  --at-ms 63000 --capture "$D/windows-exit.ppm" \
  --run-for 64 --screenshot "$D/windows-final.ppm"
rm -f "$D/blank.img" "$D/dos.img" "$D/alleycat.img" "$D/windows.img"
