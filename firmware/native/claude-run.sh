#!/bin/bash
set -eu
[ "$#" -eq 2 ] || { echo 'Usage: claude-run.sh NATIVE_BUILD chat|reopen|nowinsock'; exit 2; }
B="$1"
C="$B/claude"
NAME="$2"
copy=$'md c:\\claude\rcopy a:\\claude.exe c:\\claude\rcopy a:\\claude.ini c:\\claude\r'
steady=$'win c:\\claude\\steady.exe c:\\claude\\claude.exe\r'
clear='29,102,-102,42,107,-107,-42,-29,111,-111'
case "$NAME" in
  chat)
    install -m 644 "$B/winnet/network.img" "$C/chat.img"
    steps=(--network gateway --pcap "$C/chat.pcap" --after-line 'C:\>' --type "$copy"$'copy a:\\steady.exe c:\\claude\r'"$steady"
      --at-ms 58000 --capture "$C/chat-new.ppm"
      --at-ms 58550 --capture "$C/chat-new-later.ppm"
      --at-ms 59000 --type $'hallo\r'
      --at-ms 62900 --capture "$C/chat-hallo.ppm"
      --at-ms 63000 --type $'Was macht HIMEM.SYS?\r'
      --at-ms 69000 --capture "$C/chat-long.ppm"
      --at-ms 70000 --type $'Fehler bitte\r'
      --at-ms 75000 --capture "$C/chat-failed.ppm"
      --at-ms 76000 --key-events "$clear,56,49,-49,-56"
      --at-ms 77500 --type $'Umlaute bitte\r'
      --at-ms 82000 --capture "$C/chat-umlaut.ppm"
      --at-ms 83000 --key-events '56,49,-49,-56'
      --at-ms 84000 --type $'Abbruch bitte\r'
      --at-ms 88500 --capture "$C/chat-cut.ppm"
      --at-ms 89500 --key-events "$clear,56,62,-62,-56"
      --at-ms 92000 --key-events '56,62,-62,-56'
      --at-ms 94000 --key-events '28,-28'
      --at-ms 102000 --type $'dir c:\\claude\r'
      --at-ms 105000 --capture "$C/chat-files.ppm"
      --run-for 106) ;;
  reopen)
    install -m 644 "$C/chat.img" "$C/reopen.img"
    steps=(--network gateway --after-line 'C:\>' --type "$steady"
      --at-ms 44000 --capture "$C/reopen-started.ppm"
      --at-ms 45000 --key-events '56,38,-38,-56,108,-108,108,-108'
      --at-ms 47000 --capture "$C/reopen-chat.ppm"
      --at-ms 48000 --key-events '56,57,-57,-56,48,-48'
      --at-ms 51000 --capture "$C/reopen-maximized.ppm"
      --at-ms 52000 --key-events '15,-15,102,-102'
      --at-ms 53000 --capture "$C/reopen-order.ppm"
      --run-for 54) ;;
  nowinsock)
    install -m 644 "$B/windows/wfw311.img" "$C/nowinsock.img"
    steps=(--after-line 'C:\>' --type "$copy"$'win c:\\claude\\claude.exe\r'
      --at-ms 49000 --type $'hallo\r'
      --at-ms 52500 --key-events '56,38,-38,-56'
      --at-ms 53500 --capture "$C/nowinsock-sent.ppm"
      --run-for 54) ;;
  *) echo "Unknown run $NAME"; exit 2 ;;
esac
install -m 644 "$C/claude.img" "$C/$NAME-claude.img"
"$B/esp386dx-native" --bios "$B/bios.bin" --vga-bios "$B/vgabios.bin" --disk "$C/$NAME.img" --floppy "$C/$NAME-claude.img" \
  --boot disk --keyboard de --slice-us 512 "${steps[@]}" --screenshot "$C/$NAME-final.ppm" \
  > "$C/$NAME.log" 2>&1 || { tail -n 40 "$C/$NAME.log"; exit 1; }
