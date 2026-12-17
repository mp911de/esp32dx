#!/bin/bash
: "${WORK:?work directory}" "${BASELINE_IMG:?baseline.img with EMM386}" "${WOLF_FD:?floppy image with Wolf3D}"
Q=$(cd "$(dirname "$0")" && pwd)
b=$1; n=$2; shift 2
t0=${T0:-150000}
cp "$WOLF_FD" "$WORK/wolf-fd.img"
"$Q/run.sh" "$b" "$n" "$BASELINE_IMG" --after-line 'C:\>' --change-floppy "$WORK/wolf-fd.img" --after-line 'C:\>' --type $'a:\r' --after-line 'A:\>' --type $'wolf3d tedlevel 0 normal nowait\r' \
  --at-ms "$t0" --capture a.ppm --at-ms $((t0 + 100)) --key-events 77 --at-ms $((t0 + 6000)) --capture b.ppm --at-ms $((t0 + 12000)) --capture c.ppm --at-ms $((t0 + 12100)) --key-events -77 --run-for $((t0 / 1000 + 14)) "$@"
