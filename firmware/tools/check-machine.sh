#!/bin/bash
set -eu
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd -P)"
ROOT="$(dirname "$HERE")"
BUILD="$ROOT/build/native"
RUNS="$BUILD/machine"
PROOF_SINCE="$(date +%s)"
trap 'python3 "$ROOT/tools/gate-proof.py" check-machine $? "$PROOF_SINCE" "$RUNS"' EXIT
trap 'exit 143' TERM

[ "$#" -eq 0 ] || { echo 'Usage: check-machine.sh'; exit 2; }
"$BUILD/check-screen"
"$BUILD/text-visible-test"

boot() {
  local name="$1" probe="$2"
  shift 2
  install -m 644 "$RUNS/probe-$probe.img" "$RUNS/$name.img"
  local rc=0
  "$BUILD/esp386dx-native" --bios "$BUILD/bios.bin" --vga-bios "$BUILD/vgabios.bin" \
    --floppy "$RUNS/$name.img" --screenshot "$RUNS/$name.ppm" "$@" \
    > "$RUNS/$name.log" 2> "$RUNS/$name.err" || rc=$?
  sed -n '/^Guest text screen:/,/^MATCH\|^FAIL/p' "$RUNS/$name.log"
  return "$rc"
}

boot fpu-off fpu --expect-line '387 absent, equipment bit 0, CR0.ET 0' --timeout 20
boot fpu-on fpu --fpu on --expect-line '387 present, equipment bit 1, CR0.ET 1' --timeout 20
echo 'ok   coprocessor  off by default, on with --fpu on, seen by the Guest'
if grep -q -E '^(in|out)[wd]? 0x' "$RUNS/fpu-off.err"; then
  echo 'FAIL a boot prints a line for each access to an unclaimed port'
  exit 1
fi
echo 'ok   console      a boot prints no line for an access to an unclaimed port'

speed() {
  boot "speed-$1" speed --speed "$1" --expect ' loops counted' --timeout 30 > /dev/null
  local rate loops
  rate="$(sed -n 's/^Speed: [a-z0-9]* \([0-9]*\) clocks per Guest second$/\1/p' "$RUNS/speed-$1.log")"
  loops="$(sed -n 's/^Loops in 36 BIOS ticks: \([0-9]*\) loops counted *$/\1/p' "$RUNS/speed-$1.ppm.txt")"
  [ -n "$rate" ] && [ -n "$loops" ] || { echo "FAIL speed $1: no rate or loop count"; exit 1; }
  echo "$rate $loops"
}
read -r base_rate base_loops < <(speed default)
[ "$base_rate" -eq 58000000 ] || { echo "FAIL speed default runs $base_rate clocks per Guest second, not 58000000"; exit 1; }
echo "ok   speed default  $base_rate clocks per Guest second, $base_loops loops"
for mapping in 16mhz:16000000 33mhz:33000000 40mhz:40000000; do
  mode="${mapping%%:*}"
  expected="${mapping#*:}"
  read -r rate loops < <(speed "$mode")
  [ "$rate" -eq "$expected" ] || { echo "FAIL speed $mode runs $rate clocks per Guest second, not $expected"; exit 1; }
  permille=$((loops * base_rate * 1000 / (base_loops * expected)))
  if [ "$permille" -lt 990 ] || [ "$permille" -gt 1010 ]; then
    echo "FAIL speed $mode  $loops loops, $permille per mille of $expected against $base_rate"
    exit 1
  fi
  echo "ok   speed $mode  $expected clocks per Guest second, $loops loops, $permille per mille of the expected ratio"
done

if boot shutdown-end shutdown --on-shutdown end --expect 'never' --timeout 30; then
  echo 'FAIL the CPU shutdown did not end the run that asked for it'
  exit 1
else
  rc=$?
  [ "$rc" -eq 3 ] || { echo "FAIL a CPU shutdown ended the run with $rc, expected 3"; exit 1; }
fi
grep -q '^Guest stopped: CPU shutdown at 0000:00007C78 ' "$RUNS/shutdown-end.log"
echo 'ok   shutdown  on request the run ends with 3 and reports the stop at 0000:00007C78'
boot shutdown-reset shutdown --after-line 'Shutdown probe reached' --capture "$RUNS/shutdown-first.ppm" \
  --after-line 'Interrupt without a vector table' --capture "$RUNS/shutdown-leaving.ppm" --run-for 30
grep -q '^Interrupt without a vector table' "$RUNS/shutdown-leaving.ppm.txt"
cmp "$RUNS/shutdown-first.ppm.txt" "$RUNS/shutdown-reset.ppm.txt"
echo 'ok   shutdown  the Machine resets by default and the Guest boots to the same screen again'
