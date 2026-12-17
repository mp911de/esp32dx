#!/bin/bash
set -eu
: "${WORK:?work directory}"
Q=$(cd "$(dirname "$0")" && pwd)
n=$1; shift
D=${AOTDIR:-$WORK/out}
mkdir -p "$WORK/nat/o-$n"
o=()
shopt -s nullglob
for f in "$D"/aot_hot*.c "$D"/aot_cold*.c "$D/aot_tab.c" "$D/aot_rt.c"; do
  b=$WORK/nat/o-$n/$(basename "$f" .c).o; o+=("$b")
  clang -std=gnu11 -w -O1 -fno-strict-aliasing "$@" -I"$D" -c "$f" -o "$b" &
done
wait
AOTFLAGS="-DAOT_NATIVE -DNATIVE_PROGRAMS $* -I$D" AOTOBJS="${o[*]}" "$Q/native.sh" "$n"
