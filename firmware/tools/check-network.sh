#!/bin/bash
set -eu
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd -P)"
ROOT="$(dirname "$HERE")"
BUILD="$ROOT/build/native"
NET="$BUILD/network"
SLICE_US=64
PROOF_SINCE="$(date +%s)"
trap 'python3 "$ROOT/tools/gate-proof.py" check-network $? "$PROOF_SINCE" "$NET"' EXIT
trap 'exit 143' TERM
[ "$#" -eq 0 ] || { echo 'Usage: check-network.sh'; exit 2; }
cd "$ROOT"
mkdir -p build
"$BUILD/check-guestnet" "$NET/unit.pcap"
run_guest() {
  local name="$1" mode="$2" expected="$3"
  install -m 644 "$NET/driver.img" "$NET/$name.img"
  "$BUILD/esp386dx-native" --bios "$BUILD/bios.bin" --vga-bios "$BUILD/vgabios.bin" \
    --floppy "$NET/$name.img" --slice-us "$SLICE_US" --network "$mode" --pcap "$NET/$name.pcap" \
    --key-after 'Do you want to proceed [Y,N]?' --scan-codes 49,28 \
    --after 'A:\>' --capture "$NET/$name-before.ppm" \
    --after 'A:\>' --type $'net\r' \
    --after-line "$expected" --capture "$NET/$name-pass.ppm" \
    --expect-line 'A:\>' --timeout 90 --screenshot "$NET/$name-after.ppm" \
    > "$NET/$name.log" 2>&1
}
rc=0
run_guest guest peer NET_PASS || rc=$?
sed -n '/^Guest text screen:/,$p' "$NET/guest.log"
[ "$rc" -eq 0 ] || exit "$rc"
grep -Fxq 'Packets sent: 3, Replies received: 3, Replies lost: 0' "$NET/guest-after.ppm.txt"
python3 -I "$HERE/net-check-pcap.py" "$NET/guest.pcap"
"$BUILD/check-machine-network" "$BUILD/bios.bin" "$BUILD/vgabios.bin"
echo 'Guest network passed: three routed echo replies on the wire and zero loss on the Guest screen'
