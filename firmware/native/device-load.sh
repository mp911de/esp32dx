#!/bin/bash
set -eu
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd -P)"
ROOT="$(dirname "$HERE")"
[ "$#" -ge 2 ] || { echo 'Usage: device-load.sh BUSY RUNS [check-device.sh arguments]'; exit 2; }
BUSY="$1"
RUNS="$2"
shift 2
LOGS="$ROOT/build/device-load"
mkdir -p "$LOGS"
busy=()
stop_busy() {
  [ "${#busy[@]}" -eq 0 ] || kill "${busy[@]}" 2>/dev/null || true
}
trap stop_busy EXIT
for _ in $(seq "$BUSY"); do
  yes > /dev/null &
  busy+=("$!")
done
echo "load: $BUSY busy processes on $(sysctl -n hw.ncpu) cores"
passed=0
for run in $(seq "$RUNS"); do
  started="$(date +%s)"
  if "$ROOT/tools/check-device.sh" "$@" > "$LOGS/run-$run.log" 2>&1; then
    passed=$((passed + 1))
    echo "ok   run $run passed in $(( $(date +%s) - started )) s"
  else
    echo "FAIL run $run in $(( $(date +%s) - started )) s: $(grep -E '^FAIL|^FAILED|^Where' "$LOGS/run-$run.log" | head -2 | tr '\n' ' ')"
  fi
done
echo "load: $passed of $RUNS runs passed, logs in $LOGS"
[ "$passed" -eq "$RUNS" ]
