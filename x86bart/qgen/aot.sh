#!/bin/bash
set -eu
: "${WORK:?work directory}"
Q=$(cd "$(dirname "$0")" && pwd)
n=$1; shift
D=${AOTDIR:-$WORK/out}
mkdir -p "$WORK/nat/o-$n"
o=()
pids=()
shopt -s nullglob
for f in "$D"/aot_hot*.c "$D"/aot_cold*.c "$D/aot_tab.c" "$D/aot_rt.c"; do
  b=$WORK/nat/o-$n/$(basename "$f" .c).o; o+=("$b")
  clang -std=gnu11 -w -O1 -fno-strict-aliasing "$@" -I"$D" -c "$f" -o "$b" &
  pids+=("$!")
done
status=0
for pid in "${pids[@]}"; do
  wait "$pid" || status=$?
done
if ((status)); then exit "$status"; fi
AOTFLAGS="-DAOT_NATIVE -DNATIVE_PROGRAMS $* -I$D" AOTOBJS="${o[*]}" "$Q/native.sh" "$n"
