#!/bin/bash
set -eu
: "${QEMU:?QEMU 8.0.5 tree with qemu-tcg.patch and qemu-frontend.patch applied and built once}"
S=$(cd "$(dirname "$0")/src" && pwd)
cd "$QEMU/build"
out=${QGEN_OUT:-$PWD/qgen}
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
cp "$QEMU/tcg/tcg.c" "$tmp/tcg.c"
ln -s "$S/aot.c.inc" "$tmp/aot.c.inc"
printf -v tcg_obj '%q' "$tmp/tcg.o"
printf -v tcg_source '%q' "$tmp/tcg.c"
printf -v tcg_include '%q' "$QEMU/tcg"
printf -v qgen_exe '%q' "$out"
c=$(ninja -t commands qemu-system-i386 | grep -E -- '-c \.\./tcg/tcg\.c' | head -1)
c=${c/-MD -MQ libqemu-i386-softmmu.fa.p\/tcg_tcg.c.o -MF libqemu-i386-softmmu.fa.p\/tcg_tcg.c.o.d/}
c=${c/-o libqemu-i386-softmmu.fa.p\/tcg_tcg.c.o/-o $tcg_obj}
c=${c/-c ..\/tcg\/tcg.c/-iquote $tcg_include -c $tcg_source}
eval "$c"
l=$(ninja -t commands qemu-system-i386 | grep -- '^c++  -o qemu-system-i386-unsigned ' | head -1)
l=${l/libqemu-i386-softmmu.fa.p\/tcg_tcg.c.o/$tcg_obj}
l=${l/-o qemu-system-i386-unsigned/-o $qgen_exe}
eval "$l"
