#!/bin/bash
set -euo pipefail
clets=$1 qgen=$2
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
cd "$work"

zeros() { head -c "$1" /dev/zero; }

{
    printf 'MZ'; zeros 58; printf '\x40\x00\x00\x00'
    printf 'NE'; zeros 2; printf '\x48\x00\x09\x00'; zeros 20
    printf '\x01\x00'; zeros 4; printf '\x40\x00'; zeros 14; printf '\x04\x00'; zeros 12
    printf '\x0a\x00\x0c\x00\x00\x01\x0c\x00'
    printf '\x02\x01\x01\x00\x00\x01\x04\x00\x00'; zeros 15
    printf '\x40\xb8\xff\xff\x43\x8e\xd8\x41\xfa\x42\x9d\xcb'
    printf '\x01\x00\x02\x00\x02\x00\x01\x00\x00\x00'
} > program.exe
"$clets" program.exe
"$qgen" program.exe.cle
diff - <(grep -E '^(segments|block |  interp|  native)' program.exe.ir) <<'IR'
segments 1
block 00010000 code 00010001 1 1 1
block 00010001 interp 00010004 1 1 1
  interp 1
block 00010004 code 00010005 1 1 1
block 00010005 interp 00010007 1 1 1
  interp 5
block 00010007 code 00010008 1 1 1
block 00010008 interp 00010009 1 1 1
  interp 8
block 00010009 code 0001000a 1 1 1
block 0001000a interp 0001000b 1 1 1
  interp a
block 0001000b interp 0001000c 1 1 1
  interp b
IR
