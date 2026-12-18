#!/bin/bash
: "${WORK:?work directory}" "${BIOS:?directory with bios.bin and vgabios.bin}"
b=$1; n=$2; img=$3; shift 3
mkdir -p "$WORK/run/$n"; cd "$WORK/run/$n" || exit 1; cp "$img" d.img
perl -e 'alarm 590; exec @ARGV' "$WORK/nat/$b" --bios "$BIOS/bios.bin" --vga-bios "$BIOS/vgabios.bin" --disk d.img --keyboard de "$@" --screenshot final.ppm >log 2>err
status=$?
echo "== $n exit $status"
rm -f d.img
exit "$status"
