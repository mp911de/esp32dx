#!/bin/bash
set -eu
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd -P)"
ROOT="$(dirname "$HERE")"
BUILD="$ROOT/build/native"
WORK="$BUILD/diskview"
CHECK=(python3 -I "$ROOT/native/diskview-check.py")
PROOF_SINCE="$(date +%s)"
host=''
finish() {
  local status=$?
  if [ -n "$host" ]; then
    kill -TERM "$host" 2> /dev/null || true
    wait "$host" 2> /dev/null || true
    cat "$WORK/host.log"
  fi
  python3 "$ROOT/tools/gate-proof.py" check-diskview "$status" "$PROOF_SINCE" "$WORK/freedos" "$WORK/msdos" "$WORK"/host/*
}
trap finish EXIT
trap 'exit 143' TERM

[ "$#" -eq 0 ] || { echo 'Usage: check-diskview.sh'; exit 2; }
cd "$ROOT"
mkdir -p build
failed=0
mkdir -p "$WORK"
"${CHECK[@]}" host "$BUILD" > "$WORK/host.log" 2>&1 &
host=$!

FIRST=(
  --type $'cls\ra:\\make.bat\recho MADE\r'
  --after-line MADE --type $'cls\rdir c:\\guest\recho GUEST_LISTED\r'
  --after-line GUEST_LISTED --capture guest-dir.ppm
  --after-line GUEST_LISTED --type $'cls\rdir c:\\\recho ROOT_LISTED\r'
  --expect-line ROOT_LISTED --timeout 180 --screenshot root-dir.ppm
)
SECOND=(
  --type $'cls\rdir c:\\host\recho HOST_LISTED\r'
  --after-line HOST_LISTED --capture host-dir.ppm
  --after-line HOST_LISTED --type $'cls\rfc /b c:\\host\\big.bin a:\\big.bin\rcopy c:\\host\\read_m?1.txt con\ra:\\umlaut.bat\recho HOST_READ\r'
  --after-line HOST_READ --capture host-read.ppm
  --after-line HOST_READ --type $'cls\rdir c:\\\recho ROOT_AFTER\r'
  --after-line ROOT_AFTER --capture root-after.ppm
)

guest() {
  local kind="$1" folder="$WORK/$1" log="$2"
  shift 2
  local rc=0
  (cd "$folder" && "$BUILD/esp386dx-native" --bios "$BUILD/bios.bin" --vga-bios "$BUILD/vgabios.bin" --boot disk \
    --disk guest.img --floppy ref.img "$@") > "$folder/$log" 2>&1 || rc=$?
  sed -n '/^Guest text screen:/,$p' "$folder/$log"
  [ "$rc" -eq 0 ] || { echo "FAIL diskview $kind run $log ended with $rc"; failed=1; }
  return 0
}

FREEDOS_BOOT=(--after Turkish --type $'\r' --key-after 'No  - Return to DOS' --scan-codes '108,28' --after 'C:\>')
"${CHECK[@]}" guest-prepare "$BUILD" "$WORK/freedos" freedos
guest freedos first.log "${FREEDOS_BOOT[@]}" "${FIRST[@]}"
"${CHECK[@]}" guest-first "$BUILD" "$WORK/freedos" freedos || failed=1
guest freedos second.log "${FREEDOS_BOOT[@]}" "${SECOND[@]}" \
  --after-line ROOT_AFTER --type $'cls\ra:\\chkdsk c:\r' \
  --after 'number of free clusters' --type $'if not errorlevel 1 echo CHKDSK_OK\recho CHKDSK_DONE\r' \
  --expect-line CHKDSK_DONE --timeout 300 --screenshot chkdsk.ppm
"${CHECK[@]}" guest-second "$BUILD" "$WORK/freedos" freedos || failed=1

"${CHECK[@]}" guest-prepare "$BUILD" "$WORK/msdos" msdos
guest msdos first.log --keyboard de --after-line 'C:\>' "${FIRST[@]}"
"${CHECK[@]}" guest-first "$BUILD" "$WORK/msdos" msdos || failed=1
guest msdos second.log --keyboard de --after-line 'C:\>' "${SECOND[@]}" \
  --after-line ROOT_AFTER --type $'cls\rchkdsk c:\rif not errorlevel 1 echo CHKDSK_OK\recho CHKDSK_DONE\r' \
  --after-line CHKDSK_DONE --capture chkdsk.ppm \
  --after-line CHKDSK_DONE --type $'cls\rscandisk c: /checkonly /nosummary\r' \
  --after-line 'C:\>' --type $'if not errorlevel 1 echo SCANDISK_OK\recho SCANDISK_DONE\r' --delay-ms 15000 \
  --expect-line SCANDISK_DONE --timeout 400 --screenshot scandisk.ppm
"${CHECK[@]}" guest-second "$BUILD" "$WORK/msdos" msdos || failed=1

wait "$host" || failed=1
host=''
cat "$WORK/host.log"

if [ "$failed" -eq 0 ]; then
  echo 'check-diskview passed'
else
  echo 'check-diskview FAILED'
  exit 1
fi
