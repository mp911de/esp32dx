#!/bin/bash
set -u
: "${QEMU:?QEMU tree with build/qgen}" "${WORK:?work directory}"
cd "$WORK/${G:-g}" || exit 1
for v in '' 2; do
  rm -rf "gen$v"; mkdir -p "gen$v"
  AOT_MEM=$PWD/mem${v:-1}.bin AOT_LIST=$PWD/seeds$v.txt AOT_OUT=$PWD/gen$v perl -e 'alarm 300; exec @ARGV' "$QEMU/build/qgen" -accel tcg -M isapc -cpu 486 -L "$QEMU/pc-bios" -display none -S -nodefaults > "gen$v.log" 2>&1 || echo "FAIL $v"
done
tail -1 gen.log gen2.log
