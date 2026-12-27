#!/bin/bash
set -u
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd -P)"
ROOT="$(dirname "$HERE")"

[ "$#" -eq 0 ] || { echo 'Usage: check-host.sh'; exit 2; }
if [ -z "${IDF_PATH:-}" ] && [ -z "${ESP386_ACTIVATED:-}" ]; then
  export ESP386_ACTIVATED=1
  exec "$HERE/idf-run.sh" "$0"
fi

cd "$ROOT" || exit 1
if [ ! -f build/host/build.ninja ]; then
  cmake -S tests/host -B build/host -G Ninja > /dev/null || { echo "check-host FAILED: configure"; exit 1; }
fi
cmake --build build/host > /dev/null || { echo "check-host FAILED: build"; exit 1; }
if ctest --test-dir build/host -j 8 --no-tests=error --output-on-failure; then
  echo "check-host passed"
else
  echo "check-host FAILED"
  exit 1
fi
