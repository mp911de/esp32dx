#!/bin/bash
set -eu
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd -P)"
ROOT="$(dirname "$HERE")"
BUILD="$ROOT/build/native"
WINNET="$BUILD/winnet"
PROOF_SINCE="$(date +%s)"
trap 'python3 "$ROOT/tools/gate-proof.py" check-winnet $? "$PROOF_SINCE" "$WINNET"' EXIT
trap 'exit 143' TERM
[ "$#" -eq 0 ] || { echo 'Usage: check-winnet.sh'; exit 2; }
"$BUILD/check-dhcp"
"$BUILD/check-tcp"
"$ROOT/native/winnet-run.sh" "$BUILD" "$WINNET" "$WINNET/network.img" guest peer 512
[ "$(grep -c '^Reply from 1.1.1.1: bytes=32 .*TTL=63' "$WINNET/guest-ping.ppm.txt")" -eq 4 ]
grep -q '^Guest paging: PG_seen=1 VM_PG_seen=1$' "$WINNET/guest.log"
python3 -I "$ROOT/native/winnet-check.py" "$WINNET/guest.pcap"
python3 -I "$ROOT/native/claims.py" "$ROOT/native/winnet.claims" "$WINNET" "$BUILD/read-text"
bad() {
  local name="$1" image="$2" mode="$3" result=0
  "$ROOT/native/winnet-run.sh" "$BUILD" "$WINNET" "$image" "$name" "$mode" 512 > "$WINNET/$name-run.log" 2>&1 || result=$?
  [ "$result" -eq 1 ] || { cat "$WINNET/$name-run.log"; echo "FAIL winnet $name ended with $result"; return 1; }
  grep -q '^FAIL no match: Reply from 1.1.1.1:' "$WINNET/$name.log"
}
bad nolease "$WINNET/network.img" nolease &
NOLEASE=$!
bad silent "$WINNET/guest-run.img" silent &
SILENT=$!
bad unconfigured "$WINNET/unconfigured.img" peer &
UNCONFIGURED=$!
wait "$NOLEASE"
grep -Fqx '     This DHCP client was unable to obtain an IP network address from a' "$WINNET/nolease-ping.ppm.txt"
grep -Fqx '     DHCP server.  Do you want to see future DHCP messages?' "$WINNET/nolease-ping.ppm.txt"
python3 -I "$ROOT/native/winnet-check.py" "$WINNET/nolease.pcap" --no-lease
wait "$SILENT"
[ "$(grep -c '^Request timed out[.]$' "$WINNET/silent-ping.ppm.txt")" -eq 4 ]
wait "$UNCONFIGURED"
grep -qx 'Unable to contact IP driver, error code 0.' "$WINNET/unconfigured-ping.ppm.txt"
echo 'Windows DHCP passed: lease exchange and renewal, four routed echo pairs, screens and Windows messages without a lease, with a silent network and without the TCP/IP driver'
