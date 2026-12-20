#!/usr/bin/env bash
set -eu
: "${QEMU:?built QEMU 8.0.5 tree}"
S=$(cd "$(dirname "$0")/src" && pwd)
cd "$QEMU/build"
out=${QGEN_OUT:-$PWD/qgen}
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
ninja -t commands qemu-system-i386 > "$tmp/commands"
link=$(grep -- '^c++  -o qemu-system-i386-unsigned ' "$tmp/commands")

I=$(cd "$S/../../lisa" && pwd)
C=$(cd "$S/../../cle" && pwd)

replace() {
  local c object mine
  c=$(grep -m1 -- " -c \.\./$1\$" "$tmp/commands")
  object=${c##* -o }
  object=${object%% -c *}
  mine=$tmp/$(basename "$2").o
  eval "${c%% -MD *} -iquote $(printf '%q' "$QEMU/$(dirname "$1")") -iquote $(printf '%q' "$I") -iquote $(printf '%q' "$C") -DQGEN_BIOS=$(printf '%q' "\"$QEMU/pc-bios\"") -o $(printf '%q' "$mine") -c $(printf '%q' "$S/$2")"
  link=${link/ $object / $(printf '%q' "$mine") }
}

replace tcg/tcg.c adapter.c
replace softmmu/main.c glue.c
cc -O2 -Wall -I "$I" -c "$S/emit.c" -o "$tmp/emit.o"
cc -O2 -Wall -c "$I/ir.c" -o "$tmp/ir.o"
cc -O2 -Wall -c "$C/cle-file.c" -o "$tmp/cle-file.o"
cc -O2 -Wall -c "$C/file.c" -o "$tmp/file.o"
link=${link/-o qemu-system-i386-unsigned/-o $(printf '%q' "$out") $(printf '%q' "$tmp/emit.o") $(printf '%q' "$tmp/ir.o") $(printf '%q' "$tmp/cle-file.o") $(printf '%q' "$tmp/file.o")}
eval "$link"
