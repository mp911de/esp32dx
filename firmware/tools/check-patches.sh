#!/bin/bash
set -eu
trap '
  if [ "$?" -eq 0 ]; then
    echo "check-patches passed"
  else
    echo "check-patches FAILED"
  fi
' EXIT
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd -P)"
ROOT="$(dirname "$HERE")"
LOGS="$ROOT/build/patches"

each=0
case "$#:${1:-}" in
  0:) ;;
  1:--each) each=1 ;;
  *) echo 'Usage: check-patches.sh [--each]'; exit 2 ;;
esac
unset ESP386_WITHOUT_PATCH
cd "$ROOT"
mkdir -p "$LOGS"
findings=0
normal=()

control() {
  local without="$1" log="$LOGS/${1//\//-}" gate
  shift
  if ! ESP386_WITHOUT_PATCH="$without" cmake --workflow --preset native > "$log.build.log" 2>&1 ||
     ! grep -q 'CONTROL BUILD' "$log.build.log"; then
    echo "ERROR    $without  the build without it failed, so nothing is proven: $log.build.log"
    findings=$((findings + 1))
    return
  fi
  for gate in $(printf '%s\n' "$@" | sort -u); do
    if ESP386_WITHOUT_PATCH="$without" "tools/$gate" > "$log.$gate.log" 2>&1; then
      echo "FINDING  $without  $gate passes without it: $log.$gate.log"
      findings=$((findings + 1))
    else
      echo "proven   $without  $gate fails without it: $(grep -Ev '^(Proof|Sound):|FAILED' "$log.$gate.log" | tail -n 1)"
    fi
  done
}

for folder in patches/*/; do
  component="$(basename "$folder")"
  gates=()
  for patch in "$folder"*.patch; do
    gate="$(sed -n 's/^Gate: //p' "$patch")"
    gates+=("$gate")
    [ "$each" -eq 0 ] || control "$component/$(basename "$patch")" "$gate"
  done
  [ "$each" -eq 1 ] || control "$component" "${gates[@]}"
  normal+=("${gates[@]}")
done
if ! cmake --workflow --preset native > "$LOGS/normal.build.log" 2>&1 ||
   grep -q 'CONTROL BUILD' "$LOGS/normal.build.log"; then
  echo "ERROR    the normal build did not come back: $LOGS/normal.build.log"
  exit 1
fi
for gate in $(printf '%s\n' "${normal[@]}" | sort -u); do
  if "tools/$gate" > "$LOGS/normal-$gate.log" 2>&1; then
    echo "normal   $gate passes with all patches"
  else
    echo "ERROR    $gate fails with all patches: $LOGS/normal-$gate.log"
    findings=$((findings + 1))
  fi
done
[ "$findings" -eq 0 ]
