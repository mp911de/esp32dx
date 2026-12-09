#!/bin/bash
set -u
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd -P)"
ROOT="$(dirname "$HERE")"
IDF_ACTIVATE="${IDF_ACTIVATE:-$HOME/.espressif/tools/activate_idf_v6.1.sh}"

case "${1:-}" in
  "") ;;
  *) printf '%s\n' '# The Gate for the host checks: includes, lint and documented paths.' \
                   '#' \
                   '#   tools/check-host.sh   configure, build and run the host CTest checks, exit 1 on any finding'
     exit 2 ;;
esac

if [ -z "${IDF_PATH:-}" ] && [ -f "$IDF_ACTIVATE" ]; then
  while IFS='=' read -r key value; do
    case "$key" in
      PATH) export PATH="$value:$PATH" ;;
      SYSTEM_PATH) ;;
      *) export "$key=$value" ;;
    esac
  done < <(sh "$IDF_ACTIVATE" -e)
fi

cd "$ROOT" || exit 1
cmake -S tests/host -B build/host -G Ninja > /dev/null || { echo "check-host FAILED: configure"; exit 1; }
cmake --build build/host > /dev/null || { echo "check-host FAILED: build"; exit 1; }
if ctest --test-dir build/host --no-tests=error --output-on-failure; then
  echo "check-host passed"
else
  echo "check-host FAILED"
  exit 1
fi
