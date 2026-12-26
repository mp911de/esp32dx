#!/bin/bash
set -euo pipefail
clets=$1 damage=$2 name=$3
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
cd "$work"

{ printf 'MZ\x24\x00\x01\x00\x00\x00\x02\x00'; head -c 22 /dev/zero; printf '\xb4\x4c\xcd\x21'; } > program.exe
"$clets" program.exe

case $name in
program)
    diff <(echo c34dc253) <(tail -c 8 program.exe.cle | od -An -v -tx1 -N 4 | tr -d ' \n' && echo)
    ;;
damaged)
    "$damage" program.exe.cle
    ;;
older)
    printf '\x00\x01\x00\x00\x04\x00\x00\x00\x00\x00\x00\x00\x01\x00\x00\x00\xb4\x4c\xcd\x21\x00\x01\x00\x00\x7b\x21\xf8\x6c' > older.cle
    status=0
    "$damage" older.cle > out || status=$?
    diff <(echo "older.cle: made by an older clets without the program CRC, make it again") out
    [[ $status == 1 ]]
    ;;
*)
    exit 1
    ;;
esac
