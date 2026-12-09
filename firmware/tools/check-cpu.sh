#!/bin/bash
set -eu
trap '
  if [ "$?" -ne 0 ]; then
    echo "check-cpu FAILED"
  fi
' EXIT
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd -P)"
ROOT="$(dirname "$HERE")"

[ "$#" -eq 0 ] || { echo 'Usage: check-cpu.sh'; exit 2; }
cd "$ROOT"
mkdir -p build
if ! cmake --workflow --preset native > "$ROOT/build/native.log" 2>&1; then
  tail -n 20 "$ROOT/build/native.log"
  exit 1
fi
python3 "$ROOT/native/check-cpu.py"
