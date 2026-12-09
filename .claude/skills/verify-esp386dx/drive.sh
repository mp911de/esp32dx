#!/bin/bash
set -eu
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd -P)"
ROOT="$(cd "$HERE/../../../firmware" && pwd -P)"
BUILD="$ROOT/build/native"
RUNS="$ROOT/build/verify"

usage() {
  printf '%s\n' \
    'Usage: drive.sh doctor' \
    '       drive.sh run NAME freedos|dos|windows|IMAGE [front end arguments...]' \
    '       drive.sh clean'
  exit 2
}

doctor() {
  local bad=0 file image stale count
  for file in esp386dx-native bios.bin vgabios.bin freedos.img; do
    if [ -e "$BUILD/$file" ]; then
      echo "ok    $file"
    else
      echo "FAIL  $file is missing. Run: cd $ROOT && cmake --workflow --preset native"
      bad=1
    fi
  done
  if grep -q '^without ' "$BUILD/_deps/tiny386.stamp" 2>/dev/null; then
    echo "FAIL  control build without $(sed -n 's/^without //p' "$BUILD/_deps/tiny386.stamp"). Run: cd $ROOT && cmake --workflow --preset native"
    bad=1
  elif [ -e "$BUILD/_deps/tiny386.stamp" ]; then
    echo "ok    tiny386 with $(grep -c '\.patch ' "$BUILD/_deps/tiny386.stamp") patches"
  fi
  if [ -e "$BUILD/esp386dx-native" ]; then
    stale="$(find "$ROOT/native" "$ROOT/patches" -type f \( -name '*.c' -o -name '*.h' -o -name '*.patch' \) -newer "$BUILD/esp386dx-native" | head -n 3)"
    if [ -n "$stale" ]; then
      echo "FAIL  esp386dx-native is older than: $(echo "$stale" | tr '\n' ' '). Run: cd $ROOT && cmake --workflow --preset native"
      bad=1
    else
      echo 'ok    esp386dx-native is newer than its sources and patches'
    fi
  fi
  for image in dos/msdos622.img:dos-image windows/wfw311.img:windows-image; do
    if [ -e "$BUILD/${image%%:*}" ]; then
      echo "ok    ${image%%:*}"
    else
      echo "note  ${image%%:*} is not built. Run: cd $ROOT && cmake --build --preset native --target ${image##*:}"
    fi
  done
  count="$(pgrep -f "$BUILD/esp386dx-native" | wc -l | tr -d ' ')"
  echo "note  $count front end process(es) run from this build. Do not rebuild while one runs."
  return "$bad"
}

run() {
  [ "$#" -ge 2 ] || usage
  local name="$1" base="$2" source flag since rc=0
  shift 2
  case "$name" in *[!a-z0-9-]*|'') usage ;; esac
  case "$base" in
    freedos) source="$BUILD/freedos.img" ;;
    dos) source="$BUILD/dos/msdos622.img" ;;
    windows) source="$BUILD/windows/wfw311.img" ;;
    *) source="$base" ;;
  esac
  [ -f "$source" ] || { echo "drive.sh: no image $source. Run: drive.sh doctor"; exit 2; }
  [ ! -e "$RUNS/$name" ] || { echo "drive.sh: $RUNS/$name exists. Pick another NAME."; exit 2; }
  if [ "$(wc -c < "$source" | tr -d ' ')" -eq 1474560 ]; then flag=--floppy; else flag=--disk; fi
  mkdir -p "$RUNS/$name"
  cp "$source" "$RUNS/$name/guest.img"
  cd "$RUNS/$name"
  since="$(date +%s)"
  "$BUILD/esp386dx-native" --bios "$BUILD/bios.bin" --vga-bios "$BUILD/vgabios.bin" \
    "$flag" guest.img "$@" --screenshot final.ppm > guest.log 2>&1 || rc=$?
  sed -n '/^Guest text screen:/,$p' guest.log | tail -n 40
  echo "Run: $RUNS/$name"
  python3 "$ROOT/tools/gate-proof.py" "verify-$name" "$rc" "$since" "$RUNS/$name"
}

clean() {
  [ ! -d "$RUNS" ] || find "$RUNS" -name guest.img -type f -delete
  echo "Removed the Guest images under $RUNS. Logs, frames and proof sheets stay."
}

[ "$#" -ge 1 ] || usage
command="$1"
shift
case "$command" in
  doctor) [ "$#" -eq 0 ] || usage; doctor ;;
  run) run "$@" ;;
  clean) [ "$#" -eq 0 ] || usage; clean ;;
  *) usage ;;
esac
