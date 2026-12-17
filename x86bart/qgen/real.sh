#!/bin/bash
: "${WOLF_IMG:?disk image with Wolf3D installed}"
Q=$(cd "$(dirname "$0")" && pwd)
b=$1; n=$2; shift 2
"$Q/run.sh" "$b" "$n" "$WOLF_IMG" --after-line 'C:\>' --type $'wolf3d tedlevel 0 normal nowait\r' \
  --at-ms 70000 --capture a.ppm --at-ms 70100 --key-events 77 --at-ms 76000 --capture b.ppm --at-ms 82000 --capture c.ppm --at-ms 82100 --key-events -77 --run-for 84 "$@"
