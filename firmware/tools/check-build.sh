#!/bin/bash
set -u
PRESETS="p4pc p4pc+debug p4pc+test"
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd -P)"
ROOT="$(dirname "$HERE")"
IDF_ACTIVATE="${IDF_ACTIVATE:-$HOME/.espressif/tools/activate_idf_v6.1.sh}"

usage() {
  printf '%s\n' '# The Gate for the firmware build: every visible preset builds through its workflow.' \
                '#' \
                '#   tools/check-build.sh                 build all presets, exit 1 on any failure' \
                '#   tools/check-build.sh --preset NAME   build only that preset'
  exit 2
}

case "${1:-}" in
  --preset) PRESETS="${2:-}"; [ -n "$PRESETS" ] || usage ;;
  "") ;;
  *) usage ;;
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

TMP="$(mktemp -d "${TMPDIR:-/tmp}/esp386dx-build.XXXXXX")" || exit 1
trap 'rm -rf "$TMP"' EXIT
rc=0
for preset in $PRESETS; do
  if (cd "$ROOT" && cmake --workflow --preset "$preset" > "$TMP/build.log" 2>&1); then
    printf 'ok   build    %s\n' "$preset"
  else
    printf 'FAIL build    %s\n' "$preset"
    grep -m5 -E 'error:|CMake Error|FAILED:' "$TMP/build.log" | sed "s|$ROOT/||"
    rc=1
  fi
done

[ $rc -eq 0 ] && echo "check-build passed" || echo "check-build FAILED"
exit $rc
