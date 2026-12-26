#!/bin/bash
set -euo pipefail
clets=$1 name=$2
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
cd "$work"

refused() {
    local reason=$1 status=0
    "$clets" --format kernel kernel.sys > out 2> err || status=$?
    printf 'clets: kernel.sys: %s\n' "$reason" > expected
    diff expected err
    [[ $status == 1 && ! -s out && ! -e kernel.sys.cle ]]
}

words() { od -An -v -tx1 "$@" kernel.sys.cle | tr -d ' \n'; }

case $name in
reads)
    printf '\xe9\x05\x00\x30\x12\x90\x90\x90\xfa\xf4' > kernel.sys
    "$clets" --format kernel kernel.sys > out 2>&1
    [[ ! -s out ]]
    diff <(echo 301200000a0000000000000001000000) <(words -N 16 && echo)
    diff <(head -c 10 kernel.sys) <(tail -c +17 kernel.sys.cle | head -c 10)
    diff <(echo 38120000) <(words -j 26 -N 4 && echo)
    ;;
jump)
    printf '\xeb\x05\x00\x30\x12\x90\x90\x90\xfa\xf4' > kernel.sys
    refused "expected a DOS kernel: a near jump, then its origin"
    ;;
short)
    printf '\xe9\x05\x00\x30' > kernel.sys
    refused "expected a DOS kernel: a near jump, then its origin"
    ;;
entry-header)
    printf '\xe9\x01\x00\x30\x12\x90\x90\x90\xfa\xf4' > kernel.sys
    refused "DOS kernel entry outside the image"
    ;;
entry-end)
    printf '\xe9\x07\x00\x30\x12\x90\x90\x90\xfa\xf4' > kernel.sys
    refused "DOS kernel entry outside the image"
    ;;
origin)
    printf '\xe9\x05\x00\x31\x12\x90\x90\x90\xfa\xf4' > kernel.sys
    refused "DOS kernel origin not on a paragraph"
    ;;
segment)
    printf '\xe9\x05\x00\xf0\xff\x90\x90\x90\xfa\xf4\x90\x90\x90\x90\x90\x90\x90' > kernel.sys
    refused "DOS kernel does not fit its segment at its origin"
    ;;
*)
    exit 1
    ;;
esac
