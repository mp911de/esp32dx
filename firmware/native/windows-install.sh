#!/bin/bash
set -eu
B="$1"
W="$B/windows"
E=$'\r'
"$B/esp386dx-native" --bios "$B/bios.bin" --vga-bios "$B/vgabios.bin" \
  --disk "$W/wfw311.img" --boot disk --keyboard de \
  --after 'MODE Codeseite Ausw' --capture "$W/dos.ppm" \
  --after-line 'C:\>' --change-floppy "$W/disk1.img" \
  --after-line 'C:\>' --type $'a:setup\r' \
  --after 'Um Windows f' --capture "$W/setup-start.ppm" \
  --after 'Um Windows f' --type "$E" --after 'Taste B' --type b \
  --after 'C:\WINDOWS' --type "$E" \
  --after 'Um dies zu akzeptieren' --capture "$W/hardware.ppm" \
  --after 'Um dies zu akzeptieren' --type "$E" \
  --after 'Diskette 2' --change-floppy "$W/disk2.img" \
  --after 'Diskette 2' --type "$E" \
  --at-ms 60000 --type "esp386dx$E" --at-ms 64000 --type "$E" \
  --at-ms 68000 --key-events 56,37,-37,-56,56,32,-32,-56,56,30,-30,-56 \
  --at-ms 72000 --type "$E" \
  --at-ms 90000 --change-floppy "$W/disk3.img" --at-ms 90200 --type "$E" \
  --at-ms 110000 --capture "$W/mid-install.ppm" \
  --at-ms 126000 --change-floppy "$W/disk4.img" --at-ms 126200 --type "$E" \
  --at-ms 162000 --change-floppy "$W/disk5.img" --at-ms 162200 --type "$E" \
  --at-ms 198000 --change-floppy "$W/disk6.img" --at-ms 198200 --type "$E" \
  --at-ms 230000 --change-floppy "$W/disk7.img" --at-ms 230200 --type "$E" \
  --at-ms 248000 --capture "$W/network.ppm" \
  --at-ms 250000 --type "$E" --at-ms 254000 --type "$E" --at-ms 258000 --type "$E" \
  --at-ms 266000 --key-events 56,49,-49,-56 \
  --at-ms 268000 --capture "$W/setup-complete.ppm" \
  --at-ms 270000 --change-floppy - --at-ms 272000 --key-events 56,46,-46,-56 \
  --after 'MODE Codeseite Ausw' --capture "$W/reboot.ppm" \
  --after-line 'C:\>' --type $'echo WINDOWS_INSTALLED\r' \
  --expect-line WINDOWS_INSTALLED --timeout 400 --screenshot "$W/installed.ppm" \
  > "$W/install.log" 2>&1 || { cat "$W/install.log"; exit 1; }
cat "$W/install.log"
