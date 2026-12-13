#!/bin/bash
set -eu
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd -P)"
ROOT="$(dirname "$HERE")"
BUILD="$ROOT/build/native"
NET="$BUILD/ethernet"
PROOF_SINCE="$(date +%s)"
trap 'python3 "$ROOT/tools/gate-proof.py" check-ethernet $? "$PROOF_SINCE" "$NET"' EXIT
trap 'exit 143' TERM
[ "$#" -eq 0 ] || { echo 'Usage: check-ethernet.sh'; exit 2; }
mkdir -p "$NET"
"$BUILD/check-ethernet" "$NET"
python3 -I "$ROOT/native/ethernet-check.py" "$NET"
run_guest() {
  local name="$1" mode="$2"
  install -m 644 "$BUILD/network/driver.img" "$NET/$name.img"
  "$BUILD/esp386dx-native" --bios "$BUILD/bios.bin" --vga-bios "$BUILD/vgabios.bin" \
    --floppy "$NET/$name.img" --slice-us 512 \
    --network "$mode" --pcap "$NET/$name.pcap" \
    --key-after 'Do you want to proceed [Y,N]?' --scan-codes 49,28 \
    --after 'A:\>' --capture "$NET/$name-before.ppm" \
    --after 'A:\>' --type $'net\r' \
    --after-line NET_PASS --capture "$NET/$name-pass.ppm" \
    --expect-line 'A:\>' --timeout 90 --screenshot "$NET/$name-after.ppm" \
    > "$NET/$name.log" 2>&1
}
rc=0
run_guest guest ethernet || rc=$?
sed -n '/^Guest text screen:/,$p' "$NET/guest.log"
[ "$rc" -eq 0 ] || exit "$rc"
grep -Fxq 'Packets sent: 3, Replies received: 3, Replies lost: 0' "$NET/guest-after.ppm.txt"
python3 -I "$HERE/net-check-pcap.py" "$NET/guest.pcap"
echo 'Ethernet passed: station pcaps, load, concurrency, three routed echo replies and zero loss on the Guest screen'
