#!/bin/bash
set -eu -o pipefail
: "${WORK:?work directory}" "${WOLF_IMG:?disk image to add PFTEST.COM to}"
Q=$(cd "$(dirname "$0")" && pwd)
R=$(cd "$Q/../.." && pwd)
mkdir -p "$WORK/pf"; cp "$Q/../tests/pf/pftest.asm" "$Q/../tests/pf/none.rel" "$WORK/pf/"
cd "$WORK/pf" || exit 1
nasm -f bin -l pf.lst -o PFTEST.COM pftest.asm || exit 1
cd "$WORK" || exit 1
python3 -c "
import sys;sys.path.insert(0,'$R/firmware/native')
import importlib;Fat=importlib.import_module('net-fat').Fat
f=Fat(open('$WOLF_IMG','rb').read())
image=open('pf/PFTEST.COM','rb').read()
if 'PFTEST.COM' not in f.files(): f.add('PFTEST.COM',image)
if f.read('PFTEST.COM') != image: sys.exit('Different PFTEST.COM on disk')
open('pf/pf.img','wb').write(f.data)"
"$Q/pf.sh" trace pft >/dev/null || exit $?
grep -aE 'MATCH|FAIL' run/pft/log
T=$Q/../tools
PF=1 G=gpf O=outpf python3 "$T/seeds.py" run/pft/mem.bin run/pft/trace.txt >/dev/null
G=gpf "$Q/gen.sh" >/dev/null
PF=1 G=gpf O=outpf python3 "$T/merge.py" | tail -1
python3 "$T/glue.py" "$WORK/outpf/"
if [[ ${PF_GENERATE_ONLY:-0} != 1 ]]; then
  AOTDIR=$WORK/outpf "$Q/aot.sh" pfverify -DAOT_VERIFY -DAOT_V86
fi
