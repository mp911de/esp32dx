#!/bin/bash
set -euo pipefail
clets=$1 name=$2
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
cd "$work"

zeros() { head -c "$1" /dev/zero; }

program() {
    local flags=$1
    {
        printf 'MZ'; zeros 58; printf '\x40\x00\x00\x00'
        printf 'NE'; zeros 2; printf '\x48\x00\x06\x00'; zeros 12; printf '\x01\x00\x01\x00'; zeros 4
        printf '\x01\x00'; zeros 4; printf '\x40\x00'; zeros 14; printf '\x04\x00'; zeros 12
        printf '\x0a\x00\x04\x00%b\x04\x00' "$flags"
        printf '\x01\x01\x01\x02\x00\x00'; zeros 18
        printf '\xb8\xff\xff\xcb'
        printf '\x01\x00\x02\x00\x01\x00\x01\x00\x00\x00'
    } > program.exe
}

refused() {
    local reason=$1 status=0
    "$clets" program.exe > out 2> err || status=$?
    printf 'clets: program.exe: %s\n' "$reason" > expected
    diff expected err
    [[ $status == 1 && ! -s out && ! -e program.exe.cle ]]
}

case $name in
reads)
    program '\x00\x01'
    "$clets" program.exe > out 2>&1
    [[ ! -s out ]]
    diff <(echo 0100008004000000020000000200000004000000b8ffffcb01000000020000000100010002000100) \
         <(od -An -v -tx1 -N 40 program.exe.cle | tr -d ' \n' && echo)
    ;;
data)
    program '\x01\x01'
    refused "NE program has no code segment that can be read"
    ;;
cut)
    program '\x00\x01'
    head -c 162 program.exe > short && mv short program.exe
    refused "NE segment outside the file"
    ;;
*)
    exit 1
    ;;
esac
