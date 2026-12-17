#!/bin/bash
set -eu
: "${QEMU:?QEMU 8.0.5 tree with qemu-tcg.patch and qemu-frontend.patch applied and built once}"
S=$(cd "$(dirname "$0")/src" && pwd)
cd "$QEMU/build"
c=$(ninja -t commands qemu-system-i386 | grep -E -- '-c \.\./tcg/tcg\.c' | head -1)
c=${c/-MD -MQ libqemu-i386-softmmu.fa.p\/tcg_tcg.c.o -MF libqemu-i386-softmmu.fa.p\/tcg_tcg.c.o.d/}
c=${c/-o libqemu-i386-softmmu.fa.p\/tcg_tcg.c.o/-o $QEMU/build/qgen-tcg.o}
c=${c/-c ..\/tcg\/tcg.c/-I$S -c $QEMU/tcg/tcg.c}
eval "$c"
l=$(ninja -t commands qemu-system-i386 | grep -- '^c++  -o qemu-system-i386-unsigned ' | head -1)
l=${l/libqemu-i386-softmmu.fa.p\/tcg_tcg.c.o/$QEMU/build/qgen-tcg.o}
l=${l/-o qemu-system-i386-unsigned/-o $QEMU/build/qgen}
eval "$l"
