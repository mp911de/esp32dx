#!/bin/bash
set -eu
[ "$#" -eq 6 ] || { echo 'Usage: winnet-run.sh NATIVE_BUILD OUTPUT IMAGE NAME PEER SLICE_US'; exit 2; }
B="$1"
W="$2"
IMAGE="$3"
NAME="$4"
PEER="$5"
SLICE_US="$6"
install -m 644 "$IMAGE" "$W/$NAME-run.img"
if [ "$PEER" = nolease ]; then
  "$B/esp386dx-native" --bios "$B/bios.bin" --vga-bios "$B/vgabios.bin" \
    --disk "$W/$NAME-run.img" --keyboard de --network "$PEER" --slice-us "$SLICE_US" --pcap "$W/$NAME.pcap" \
    --after-line 'C:\>' --type $'win\r' \
    --at-ms 100265 --capture "$W/$NAME-ping.ppm" \
    --expect 'Reply from 1.1.1.1:' --timeout 102 --screenshot "$W/$NAME-final.ppm" \
    > "$W/$NAME.log" 2>&1 || { tail -n 40 "$W/$NAME.log"; exit 1; }
  exit 0
fi
"$B/esp386dx-native" --bios "$B/bios.bin" --vga-bios "$B/vgabios.bin" \
  --disk "$W/$NAME-run.img" --keyboard de --network "$PEER" --slice-us "$SLICE_US" --pcap "$W/$NAME.pcap" \
  --after-line 'C:\>' --type $'win\r' \
  --at-ms 44000 --capture "$W/$NAME-desktop.ppm" \
  --at-ms 46000 --key-events 42,62,-62,-42 \
  --at-ms 50000 --key-events 56,32,-32,-56,30,-30 \
  --at-ms 52000 --type $'command\r' \
  --at-ms 64000 --capture "$W/$NAME-dos-box.ppm" \
  --at-ms 70000 --type $'c:\\tcpip\\ping.exe 1.1.1.1\r' \
  --at-ms 82000 --capture "$W/$NAME-ping.ppm" \
  --at-ms 112000 --capture "$W/$NAME-renewal.ppm" \
  --expect 'Reply from 1.1.1.1:' --timeout 114 --screenshot "$W/$NAME-final.ppm" \
  > "$W/$NAME.log" 2>&1 || { tail -n 40 "$W/$NAME.log"; exit 1; }
