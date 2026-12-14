#!/bin/bash
set -u
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd -P)"
ROOT="$(dirname "$HERE")"
IDF="$HERE/idf-run.sh"

[ "$#" -eq 0 ] || { echo 'Usage: check-host.sh'; exit 2; }

cd "$ROOT" || exit 1
"$IDF" cmake -S tests/host -B build/host -G Ninja > /dev/null || { echo "check-host FAILED: configure"; exit 1; }
"$IDF" cmake --build build/host > /dev/null || { echo "check-host FAILED: build"; exit 1; }
if "$IDF" ctest --test-dir build/host --no-tests=error --output-on-failure; then
  echo "check-host passed"
else
  echo "check-host FAILED"
  exit 1
fi
