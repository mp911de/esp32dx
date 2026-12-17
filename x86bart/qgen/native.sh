#!/bin/bash
set -eu
: "${WORK:?work directory}" "${NATIVE:?native Mac build directory}" "${T386:?patched tiny386 source tree}"
out=$1; shift
mkdir -p "$WORK/nat"
cd "$NATIVE"
c=$(ninja -t commands esp386dx-native | grep -- '-c .*fast/fast.c$')
c=${c//$NATIVE\/_deps\/tiny386-src/$T386}; c=${c%% -MD *}
eval "$c -w ${AOTFLAGS:-} -c $T386/fast/fast.c -o $WORK/nat/$out.o"
for f in vga pc i8257 fmopl adlib; do
  c=$(ninja -t commands esp386dx-native | grep -- "-c .*tiny386-src/$f.c\$")
  c=${c//$NATIVE\/_deps\/tiny386-src/$T386}; c=${c%% -MD *}
  eval "$c -w ${VGAFLAGS:-} -c $T386/$f.c -o $WORK/nat/$out-$f.o"
done
l=$(ninja -t commands esp386dx-native | grep -- '-o esp386dx-native ')
l=${l#: && }; l=${l% && :}
l=${l/-o esp386dx-native/$WORK/nat/$out.o $WORK/nat/$out-vga.o $WORK/nat/$out-pc.o $WORK/nat/$out-i8257.o $WORK/nat/$out-fmopl.o $WORK/nat/$out-adlib.o ${AOTOBJS:-} -o $WORK/nat/$out}
eval "$l"
