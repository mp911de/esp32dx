#!/bin/bash
set -u
: "${QEMU:?QEMU tree with build/qgen}" "${WORK:?work directory}"
T=$(cd "$(dirname "$0")/../tools/topbench" && pwd)
cd "$WORK" || exit 1
python3 "$T/seeds.py" >/dev/null
python3 - <<'P'
import os
X = os.environ['WORK'] + '/'
o = open(X + 'seeds2.txt', 'w')
for l in open(X + 'seeds.txt'):
  w, a, b = l.split(); a = int(a, 16); b = int(b, 16)
  o.write(f'{w} {a+0xd0:x} {b+0xd0:x}\n' if w == 'range' else f'{w} {a+0xd:x} {b:x}\n')
P
mkdir -p gen gen2 out
for v in '' 2; do
  r=loop; [ "$v" = 2 ] && r=disk2
  AOT_MEM=$WORK/run/$r/mem.bin AOT_LIST=$WORK/seeds$v.txt AOT_OUT=$WORK/gen$v perl -e 'alarm 100; exec @ARGV' "$QEMU/build/qgen" -accel tcg -M isapc -cpu 486 -L "$QEMU/pc-bios" -display none -S -nodefaults 2>"gen$v.log" || echo FAIL
done
python3 "$T/merge.py"
