#!/usr/bin/env bash
set -eu
: "${QEMU:?built QEMU 8.0.5 tree}" "${IR_LIB:?built libir.a}"
S=$(cd "$(dirname "$0")/src" && pwd)
cd "$QEMU/build"
out=${QGEN_OUT:-$PWD/qgen}
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
ninja -t commands qemu-system-i386 > "$tmp/commands"
link=$(grep -- '^c++  -o qemu-system-i386-unsigned ' "$tmp/commands")

I=$(cd "$S/../../ir" && pwd)
C=$(cd "$S/../../cle" && pwd)
L=$(cd "$S/../../cli" && pwd)

replace() {
  local c object mine
  c=$(grep -m1 -- " -c \.\./$1\$" "$tmp/commands")
  object=${c##* -o }
  object=${object%% -c *}
  mine=$tmp/$(basename "$2").o
  eval "${c%% -MD *} -iquote $(printf '%q' "$QEMU/$(dirname "$1")") -iquote $(printf '%q' "$I") -iquote $(printf '%q' "$C") -iquote $(printf '%q' "$L") -DQGEN_BIOS=$(printf '%q' "\"$QEMU/pc-bios\"") -o $(printf '%q' "$mine") -c $(printf '%q' "$S/$2")"
  link=${link/ $object / $(printf '%q' "$mine") }
}

replace tcg/tcg.c adapter.c
replace softmmu/main.c glue.c
cc -O2 -Wall -I "$I" -c "$S/emit.c" -o "$tmp/emit.o"
cc -O3 -flto -Wall -I "$I" -c "$S/table.c" -o "$tmp/table.o"
cc -O3 -flto -Wall -I "$I" -c "$S/value.c" -o "$tmp/value.o"
cc -O3 -flto -Wall -I "$I" -c "$S/vector.c" -o "$tmp/vector.o"
cc -O2 -Wall -c "$C/cle-file.c" -o "$tmp/cle-file.o"
cc -O2 -Wall -c "$C/file.c" -o "$tmp/file.o"
cc -O2 -Wall -c "$L/cli.c" -o "$tmp/cli.o"
link=${link/ libcommon.fa.p\/ui_cocoa.m.o / }
link=${link/ -framework Cocoa / }
link=${link/-o qemu-system-i386-unsigned/-o $(printf '%q' "$out") $(printf '%q' "$tmp/emit.o") $(printf '%q' "$tmp/table.o") $(printf '%q' "$tmp/value.o") $(printf '%q' "$tmp/vector.o") $(printf '%q' "$IR_LIB") $(printf '%q' "$tmp/cle-file.o") $(printf '%q' "$tmp/file.o") $(printf '%q' "$tmp/cli.o")}
eval "$link"
