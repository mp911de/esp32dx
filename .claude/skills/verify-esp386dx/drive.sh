#!/bin/bash
set -eu
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd -P)"
ROOT="$(cd "$HERE/../../../firmware" && pwd -P)"
BUILD="$ROOT/build/native"
MAC="$ROOT/build/mac/esp386dx.elf"
RUNS="$ROOT/build/verify"

usage() {
  printf '%s\n' \
    'Usage: drive.sh doctor' \
    '       drive.sh run NAME freedos|dos|windows|IMAGE [front end arguments...]' \
    '       drive.sh mac NAME freedos|dos|windows|IMAGE preboot|running COMMAND [ARGUMENTS...]' \
    '       drive.sh clean'
  exit 2
}

older() {
  local built="$1"
  shift
  find "$@" -type f \( -name '*.c' -o -name '*.h' -o -name '*.patch' -o -name '*.cmake' -o -name 'CMakeLists.txt' \) -newer "$built" | head -n 3 | tr '\n' ' '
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
  if [ -e "$BUILD/esp386dx-native" ]; then
    stale="$(older "$BUILD/esp386dx-native" "$ROOT/native" "$ROOT/components" "$ROOT/cmake" "$ROOT/patches")"
    if [ -n "$stale" ]; then
      echo "FAIL  esp386dx-native is older than: $stale. Run: cd $ROOT && cmake --workflow --preset native"
      bad=1
    else
      echo 'ok    esp386dx-native is newer than its sources and patches'
    fi
  fi
  if [ -e "$MAC" ]; then
    stale="$(older "$MAC" "$ROOT/main" "$ROOT/components" "$ROOT/cmake" "$ROOT/patches")"
    if [ -n "$stale" ]; then
      echo "FAIL  the Mac process is older than: $stale. Run: cd $ROOT && tools/idf-run.sh cmake --workflow --preset mac"
      bad=1
    else
      echo 'ok    the Mac process is newer than its sources and patches'
    fi
  else
    echo "note  the Mac process is not built. Run: cd $ROOT && tools/idf-run.sh cmake --workflow --preset mac"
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
  count="$(pgrep -f "$MAC" | wc -l | tr -d ' ')"
  echo "note  $count Mac process(es) run from this build. Do not rebuild while one runs."
  return "$bad"
}

folder() {
  local name="$1" base="$2"
  case "$name" in *[!a-z0-9-]*|'') usage ;; esac
  case "$base" in
    freedos) SOURCE="$BUILD/freedos.img" ;;
    dos) SOURCE="$BUILD/dos/msdos622.img" ;;
    windows) SOURCE="$BUILD/windows/wfw311.img" ;;
    *) SOURCE="$base" ;;
  esac
  [ -f "$SOURCE" ] || { echo "drive.sh: no image $SOURCE. Run: drive.sh doctor"; exit 2; }
  [ ! -e "$RUNS/$name" ] || { echo "drive.sh: $RUNS/$name exists. Pick another NAME."; exit 2; }
  if [ "$(wc -c < "$SOURCE" | tr -d ' ')" -eq 1474560 ]; then KIND=floppy; else KIND=disk; fi
  mkdir -p "$RUNS/$name"
  cp "$SOURCE" "$RUNS/$name/guest.img"
}

run() {
  [ "$#" -ge 2 ] || usage
  local name="$1" since rc=0
  folder "$1" "$2"
  shift 2
  cd "$RUNS/$name"
  since="$(date +%s)"
  "$BUILD/esp386dx-native" --bios "$BUILD/bios.bin" --vga-bios "$BUILD/vgabios.bin" \
    "--$KIND" guest.img "$@" --screenshot final.ppm > guest.log 2>&1 || rc=$?
  sed -n '/^Guest text screen:/,$p' guest.log | tail -n 40
  echo "Run: $RUNS/$name"
  python3 "$ROOT/tools/gate-proof.py" "verify-$name" "$rc" "$since" "$RUNS/$name"
}

mac() {
  [ "$#" -ge 4 ] || usage
  local name="$1" state="$3" medium rc=0
  case "$state" in preboot|running) ;; *) usage ;; esac
  [ -x "$MAC" ] || { echo "drive.sh: no Mac process. Run: drive.sh doctor"; exit 2; }
  folder "$1" "$2"
  shift 3
  cd "$RUNS/$name"
  if [ "$KIND" = floppy ]; then medium=ESP386_FLOPPY; else medium=ESP386_DISK; fi
  . "$HERE/../../../firmware/tools/mac-process.sh"
  trap 'mac_stop' EXIT
  mac_start "$PWD/device.log" ESP386_STORAGE="$PWD/storage" ESP386_SETTINGS="$PWD/settings" \
    ESP386_BIOS="$BUILD/bios.bin" ESP386_VGA_BIOS="$BUILD/vgabios.bin" "$medium=$PWD/guest.img"
  if [ "$state" = preboot ]; then
    mac_state '"state":"preboot"' 'the Pre-boot screen did not appear'
  else
    mac_boot
  fi
  MAC_BASE="$MAC_BASE" MAC_API="$ROOT/tools/api.sh" "$@" || rc=$?
  trap - EXIT
  mac_stop || rc=1
  echo "Run: $RUNS/$name"
  if [ "$rc" -eq 0 ]; then echo "verify-$name passed"; else echo "verify-$name FAILED"; fi
  return "$rc"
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
  mac) mac "$@" ;;
  clean) [ "$#" -eq 0 ] || usage; clean ;;
  *) usage ;;
esac
