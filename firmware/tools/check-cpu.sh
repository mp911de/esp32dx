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
python3 "$ROOT/native/check-cpu.py"
