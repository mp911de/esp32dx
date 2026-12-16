#!/bin/bash
set -eu
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd -P)"
BUILD="$ROOT/build/native"
OUT="$ROOT/build/capture"
usage() {
  echo 'Usage: check-capture.sh [--seconds SECONDS] [--line-out INPUT] [HOST[:PORT]]'
  echo 'INPUT is the Mac audio input that the line-out of the Device is plugged into. Without HOST the Mac process runs.'
  exit 2
}
RUN=()
LINE=''
MAC=1
while [ "$#" -gt 0 ]; do
  case "$1" in
    --seconds) [ "$#" -ge 2 ] || usage; RUN+=(--seconds "$2"); shift 2 ;;
    --line-out) [ "$#" -ge 2 ] || usage; LINE="$2"; RUN+=(--line-out "$2"); shift 2 ;;
    -*) usage ;;
    *) RUN+=(--target "$1"); MAC=0; shift ;;
  esac
done
trap 'exit 143' TERM
rm -rf "$OUT"
mkdir -p "$OUT/unit"
"$BUILD/capture-test" "$OUT/unit"
rm -rf "$OUT/unit"
python3 "$ROOT/native/capture-check.py" "$BUILD" "$OUT" ${RUN[@]+"${RUN[@]}"}
python3 -I "$ROOT/native/sound-signal.py" live "$OUT/joined.wav"
"$BUILD/lineout-compare" --self-test "$OUT/joined.wav"
if [ "$MAC" -eq 1 ]; then
  python3 "$ROOT/native/capture-check.py" "$BUILD" "$OUT/slow" --seconds 12 --slow-card 30
fi
[ -z "$LINE" ] || "$BUILD/lineout-compare" "$OUT/joined.wav" "$OUT/line-out.wav"
echo "Recording: $OUT/joined.wav"
echo 'check-capture passed'
