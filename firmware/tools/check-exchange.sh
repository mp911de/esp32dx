#!/bin/bash
set -eu
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd -P)"
ROOT="$(dirname "$HERE")"
BUILD="$ROOT/build/native"
WORK="$BUILD/exchange"
PROOF_SINCE="$(date +%s)"
trap 'python3 "$ROOT/tools/gate-proof.py" check-exchange $? "$PROOF_SINCE" "$WORK/freedos" "$WORK/msdos" "$WORK/read-freedos" "$WORK/read-msdos"' EXIT

[ "$#" -eq 0 ] || { echo 'Usage: check-exchange.sh'; exit 2; }
cd "$ROOT"
mkdir -p build
python3 "$ROOT/native/exchange-check.py" "$BUILD"
mkdir -p "$WORK/hold"
"$BUILD/storage-hold-test" "$WORK/hold"
"$BUILD/exchange-machine-test" "$BUILD/bios.bin" "$BUILD/vgabios.bin" "$WORK/one" "$WORK/two" "$WORK/one.iso" \
  "$WORK/before" "$WORK/after"

MEDIA_CHECK_MS=7100
READ=$'cls\rcopy d:\\read_m?1.txt con\rcopy d:\\aux?1.txt con\rtype d:\\deep\\l2\\l3\\l4\\l5\\l6\\l7\\note.txt\rfc /b d:\\big.txt a:\\big.txt\recho ONE_READ\r'
steps() {
  STEPS=(
  --after-line ONE_LISTED --capture one-dir.ppm
  --after-line ONE_LISTED --type "$READ"
  --after-line ONE_READ --capture one-read.ppm
  --after-line ONE_READ --change-cdrom "$WORK/two"
  --after-line ONE_READ --type $'cls\rdir d:\\\recho CHANGE_SEEN\r' ${1:+--delay-ms "$1"}
  --after-line CHANGE_SEEN --capture change-dir.ppm
  --after-line CHANGE_SEEN --type $'cls\rdir d:\\\recho TWO_LISTED\r'
  --after-line TWO_LISTED --capture two-dir.ppm
  --after-line TWO_LISTED --type $'cls\rcopy d:\\read_m?1.txt con\rcopy d:\\new.txt con\recho TWO_READ\r'
  --after-line TWO_READ --capture two-read.ppm
  )
}

expect_lines() {
  local file="$1"
  shift
  for pattern in "$@"; do
    if ! grep -Eq "$pattern" "$file"; then
      echo "FAIL exchange $(basename "$file") lacks a line matching $pattern"
      return 1
    fi
  done
}

assert_guest() {
  local run="$1" same="$2"
  expect_lines "$run/one-dir.ppm.txt" '^READ_M~1 +TXT +19 ' '^LONG_F~1 +TEX +17 ' '^LONG_F~2 +TEX +18 ' \
    '^A_B_C~1 +D +17 ' '^EMPTY +DAT +0 ' '^UPPER +TXT ' '^LOWER +TXT ' '^_N_COD~1 +TXT +14 ' \
    '^BIG +TXT +660[,.]000 ' '^BINARY +BIN +256[,.]004 ' '^DEEP +<DIR>' '^AUX~1 +TXT +19 '
  expect_lines "$run/one-read.ppm.txt" '^Exchange disc one$' '^A DOS device name$' '^Seven levels down$' "$same"
  expect_lines "$run/change-dir.ppm.txt" '^NEW +TXT +20 ' '^READ_M~1 +TXT +19 '
  expect_lines "$run/two-dir.ppm.txt" '^NEW +TXT +20 ' '^READ_M~1 +TXT +19 '
  expect_lines "$run/two-read.ppm.txt" '^Exchange disc two$' '^Added for disc two$'
  if grep -Eq '^UPPER +TXT' "$run/change-dir.ppm.txt" "$run/two-dir.ppm.txt" || grep -Eiq 'HIDDEN|JUNK' "$run/one-dir.ppm.txt" "$run/two-dir.ppm.txt" ||
     grep -q 'Exchange disc one' "$run/two-read.ppm.txt" ||
     grep -Eiq 'error|not ready|abort|fail|invalid|Fehler|nicht bereit|Abbrechen' \
       "$run/one-dir.ppm.txt" "$run/one-read.ppm.txt" "$run/two-dir.ppm.txt" "$run/two-read.ppm.txt"; then
    echo "FAIL exchange $run shows a stale or broken disc"
    return 1
  fi
  echo "ok   exchange $(basename "$run") lists and reads disc one, then lists disc two in the first DIR after the change"
}

steps "$MEDIA_CHECK_MS"
FREEDOS="$WORK/freedos"
rm -rf "$FREEDOS"
mkdir -p "$FREEDOS"
install -m 644 "$BUILD/freedos-cdrom.img" "$FREEDOS/guest.img"
install -m 644 "$WORK/reference.img" "$FREEDOS/reference.img"
rc=0
(cd "$FREEDOS" && "$BUILD/esp386dx-native" --bios "$BUILD/bios.bin" --vga-bios "$BUILD/vgabios.bin" --boot disk \
  --disk guest.img --floppy reference.img --cdrom "$WORK/one" \
  --after Turkish --type $'\r' \
  --key-after 'No  - Return to DOS' --scan-codes 108,28 \
  --after 'C:\>' --type $'cls\rdir d:\\\recho ONE_LISTED\r' \
  "${STEPS[@]}" \
  --after-line TWO_READ --change-cdrom "$WORK/one.iso" \
  --after-line TWO_READ --type $'cls\rdir d:\\\recho ISO_LISTED\r' --delay-ms "$MEDIA_CHECK_MS" \
  --after-line ISO_LISTED --capture iso-dir.ppm \
  --after-line ISO_LISTED --type $'cls\rcopy d:\\upper.txt con\recho ISO_READ\r' \
  --after-line ISO_READ --capture iso-read.ppm \
  --after-line ISO_READ --change-cdrom "$WORK/two.iso" \
  --after-line ISO_READ --type $'cls\rdir d:\\\recho ISO_TWO_LISTED\r' --delay-ms "$MEDIA_CHECK_MS" \
  --after-line ISO_TWO_LISTED --capture iso-two-dir.ppm \
  --after-line ISO_TWO_LISTED --change-cdrom - \
  --after-line ISO_TWO_LISTED --type $'cls\rcopy d:\\big.txt nul\r' --delay-ms 2000 \
  --expect 'not ready' --timeout 180 --screenshot empty.ppm) > "$FREEDOS/guest.log" 2>&1 || rc=$?
sed -n '/^Guest text screen:/,$p' "$FREEDOS/guest.log" > "$FREEDOS/screens.txt"
cat "$FREEDOS/screens.txt"
[ "$rc" -eq 0 ] || exit "$rc"
assert_guest "$FREEDOS" '^No differences$'
expect_lines "$FREEDOS/iso-dir.ppm.txt" '^UPPER +TXT +17 '
expect_lines "$FREEDOS/iso-read.ppm.txt" '^Upper case name$' '^ISO_READ$'
expect_lines "$FREEDOS/iso-two-dir.ppm.txt" '^NEW +TXT +20 ' '^ISO_TWO_LISTED$'
if grep -Eq '^NEW +TXT' "$FREEDOS/iso-dir.ppm.txt" || grep -Eq '^UPPER +TXT' "$FREEDOS/iso-two-dir.ppm.txt" ||
   grep -Eq '^READ_M~1 +TXT' "$FREEDOS/empty.ppm.txt"; then
  echo 'FAIL folder to ISO, ISO to ISO or empty retained the old disc'
  exit 1
fi
echo "ok   FreeDOS lists the new disc in the first DIR $MEDIA_CHECK_MS ms after folder to folder, folder to ISO and ISO to ISO, and reports an empty drive"

steps
MSDOS="$WORK/msdos"
rm -rf "$MSDOS"
mkdir -p "$MSDOS"
install -m 644 "$BUILD/dos/msdos622.img" "$MSDOS/guest.img"
install -m 644 "$WORK/reference.img" "$MSDOS/reference.img"
install -m 644 "$BUILD/dos-cdrom/driver.img" "$MSDOS/driver.img"
rc=0
(cd "$MSDOS" && "$BUILD/esp386dx-native" --bios "$BUILD/bios.bin" --vga-bios "$BUILD/vgabios.bin" \
  --boot disk --disk guest.img --floppy driver.img --keyboard de \
  --after-line 'C:\>' --type $'copy a:\\udvd2.sys c:\\dos\\udvd2.sys\recho DEVICE=C:\\DOS\\UDVD2.SYS /D:MSCD001 /UX>>C:\\CONFIG.SYS\recho DRIVER_READY\r' \
  --expect-line DRIVER_READY --timeout 90 --screenshot config.ppm) > "$MSDOS/config.log" 2>&1 || rc=$?
[ "$rc" -eq 0 ] || { sed -n '/^Guest text screen:/,$p' "$MSDOS/config.log"; exit "$rc"; }
(cd "$MSDOS" && "$BUILD/esp386dx-native" --bios "$BUILD/bios.bin" --vga-bios "$BUILD/vgabios.bin" --boot disk \
  --disk guest.img --floppy reference.img --cdrom "$WORK/one" --keyboard de \
  --after-line 'C:\>' --type $'mscdex /d:MSCD001 /l:d\r' \
  --after 'Laufwerk D: = Treiber' --type $'cls\rdir d:\\\recho ONE_LISTED\r' \
  "${STEPS[@]}" \
  --after-line TWO_READ --change-cdrom "$WORK/one.iso" \
  --after-line TWO_READ --type $'cls\rdir d:\\\recho MSDOS_ISO_LISTED\r' \
  --after-line MSDOS_ISO_LISTED --capture iso-dir.ppm \
  --after-line MSDOS_ISO_LISTED --type $'cls\rcopy d:\\read_m?1.txt con\recho MSDOS_ISO_READ\r' \
  --after-line MSDOS_ISO_READ --capture iso-read.ppm \
  --after-line MSDOS_ISO_READ --change-cdrom "$WORK/two.iso" \
  --after-line MSDOS_ISO_READ --type $'cls\rdir d:\\\recho MSDOS_ISO_TWO\r' \
  --expect-line MSDOS_ISO_TWO --timeout 180 --screenshot iso-two-dir.ppm) > "$MSDOS/guest.log" 2>&1 || rc=$?
sed -n '/^Guest text screen:/,$p' "$MSDOS/guest.log" > "$MSDOS/screens.txt"
cat "$MSDOS/screens.txt"
[ "$rc" -eq 0 ] || exit "$rc"
assert_guest "$MSDOS" '^FC: Keine Unterschiede gefunden$'
expect_lines "$MSDOS/iso-read.ppm.txt" '^Exchange disc one$' '^MSDOS_ISO_READ$'
expect_lines "$MSDOS/iso-two-dir.ppm.txt" '^NEW +TXT +20 ' '^MSDOS_ISO_TWO$'
for screen in change-dir iso-dir iso-two-dir; do
  if grep -Eq "^$([ "$screen" = iso-dir ] && echo NEW || echo UPPER) +TXT" "$MSDOS/$screen.ppm.txt"; then
    echo "FAIL exchange the first DIR after the change in MS-DOS lists the old disc: $screen"
    exit 1
  fi
done
expect_lines "$MSDOS/change-dir.ppm.txt" '^NEW +TXT +20 '
expect_lines "$MSDOS/iso-dir.ppm.txt" '^UPPER +TXT +17 '
echo 'ok   exchange MS-DOS lists the new disc in the first DIR after folder to folder, folder to ISO and ISO to ISO'

changed_in_read() {
  local run="$WORK/read-$1" image="$2"
  shift 2
  rm -rf "$run"
  mkdir -p "$run"
  install -m 644 "$image" "$run/guest.img"
  rc=0
  (cd "$run" && "$BUILD/esp386dx-native" --bios "$BUILD/bios.bin" --vga-bios "$BUILD/vgabios.bin" --boot disk \
    --disk guest.img --cdrom "$WORK/before" "$@" \
    --expect-line AFTER_READ --timeout 120 --screenshot after-read.ppm) > "$run/guest.log" 2>&1 || rc=$?
  sed -n '/^Guest text screen:/,$p' "$run/guest.log" > "$run/screens.txt"
  cat "$run/screens.txt"
  [ "$rc" -eq 0 ] || exit "$rc"
  expect_lines "$run/guest.log" \
    "^CD changed during a read: .*, the drive holds sector $CUT_AT of the READ of $READ_SECTORS sectors from sector $READ_FROM\$"
  expect_lines "$run/before-read.ppm.txt" '^The disc before the change$'
  expect_lines "$run/after-read.ppm.txt" '^The disc after the change$'
}
READ_FROM=21
READ_SECTORS=30
CUT_AT=35
COPY=(
  --after-line BEFORE_READ --capture before-read.ppm
  --after-line BEFORE_READ --type $'cls\rcopy d:\\change.txt c:\\got.txt'
  --after 'c:\got.txt' --change-cdrom-in-read "$WORK/after" --read "$READ_FROM,$READ_SECTORS,$CUT_AT"
  --after 'c:\got.txt' --type $'\r'
)
KEPT=$'cls\rdir c:\\got.txt\rtype d:\\disc.txt\recho AFTER_READ\r'
changed_in_read freedos "$BUILD/freedos-cdrom.img" \
  --after Turkish --type $'\r' \
  --key-after 'No  - Return to DOS' --scan-codes 108,28 \
  --after 'C:\>' --type $'cls\rtype d:\\disc.txt\recho BEFORE_READ\r' \
  "${COPY[@]}" \
  --after "Unable to read from file 'd:\\change.txt'" --capture ended-read.ppm \
  --after "Unable to read from file 'd:\\change.txt'" --type "$KEPT" --delay-ms "$MEDIA_CHECK_MS"
expect_lines "$WORK/read-freedos/ended-read.ppm.txt" "^Unable to read from file 'd:.change.txt'$"
expect_lines "$WORK/read-freedos/after-read.ppm.txt" '^File not found.$'
changed_in_read msdos "$MSDOS/guest.img" --keyboard de \
  --after-line 'C:\>' --type $'mscdex /d:MSCD001 /l:d\r' \
  --after 'Laufwerk D: = Treiber' --type $'cls\rtype d:\\disc.txt\recho BEFORE_READ\r' \
  "${COPY[@]}" \
  --after '(U)ebergehen?' --capture ended-read.ppm \
  --after '(U)ebergehen?' --type a \
  --after-line 'C:\>' --type "$KEPT"
expect_lines "$WORK/read-msdos/ended-read.ppm.txt" '^CDR101: Nicht bereit beim Lesen von Laufwerk D$'
expect_lines "$WORK/read-msdos/after-read.ppm.txt" '^Datei nicht gefunden$'
echo "ok   exchange a disc change at sector $CUT_AT of the READ of $READ_SECTORS sectors from sector $READ_FROM ends a copy in FreeDOS and MS-DOS with the read error of DOS, no file, then the new disc"
python3 "$ROOT/native/exchange-startup.py" "$ROOT/build/mac/esp386dx.elf" "$WORK/startup"
