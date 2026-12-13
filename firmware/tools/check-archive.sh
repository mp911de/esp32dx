#!/bin/bash
set -eu
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd -P)"
ROOT="$(dirname "$HERE")"

[ "$#" -eq 0 ] || { echo 'Usage: check-archive.sh'; exit 2; }
cd "$ROOT"
mkdir -p build
if python3 "$ROOT/native/archive-check.py" "$ROOT/build/native"; then
  echo 'check-archive passed'
else
  echo 'check-archive FAILED'
  exit 1
fi
