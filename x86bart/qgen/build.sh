#!/bin/bash
set -eu
: "${QEMU:?built QEMU 8.0.5 tree}"
S=$(cd "$(dirname "$0")/src" && pwd)
cd "$QEMU/build"
out=${QGEN_OUT:-$PWD/qgen}
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
commands=$(ninja -t commands qemu-system-i386)
link=$(grep -- '^c++  -o qemu-system-i386-unsigned ' <<<"$commands")

I=$(cd "$S/../../lisa" && pwd)

replace() {
  local c object mine
  c=$(grep -- " -c \.\./$1\$" <<<"$commands" | head -1)
  object=${c##* -o }
  object=${object%% -c *}
  mine=$tmp/$(basename "$2").o
  eval "${c%% -MD *} -iquote $(printf '%q' "$QEMU/$(dirname "$1")") -iquote $(printf '%q' "$I") -o $(printf '%q' "$mine") -c $(printf '%q' "$S/$2")"
  link=${link/ $object / $(printf '%q' "$mine") }
}

replace tcg/tcg.c adapter.c
replace softmmu/main.c glue.c
cc -O2 -Wall -I "$I" -c "$S/emit.c" -o "$tmp/emit.o"
cc -O2 -Wall -c "$I/ir.c" -o "$tmp/ir.o"
link=${link/-o qemu-system-i386-unsigned/-o $(printf '%q' "$out") $(printf '%q' "$tmp/emit.o") $(printf '%q' "$tmp/ir.o")}
eval "$link"
