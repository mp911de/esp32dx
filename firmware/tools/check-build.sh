#!/bin/bash
set -u
VARIANTS="p4pc+radio+trace radio"
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd -P)"
ROOT="$(dirname "$HERE")"

usage() {
  echo 'Usage: check-build.sh [VARIANT]'
  echo "Default: $VARIANTS, the largest variant and the Radio module firmware"
  exit 2
}

[ "$#" -le 1 ] || usage
case "${1:-}" in
  -*) usage ;;
  "") ;;
  *) VARIANTS="$1" ;;
esac
if [ -z "${IDF_PATH:-}" ] && [ -z "${ESP386_ACTIVATED:-}" ]; then
  export ESP386_ACTIVATED=1
  exec "$HERE/idf-run.sh" "$0" "$@"
fi

stale() {
  [ ! -f "$2/build.ninja" ] ||
    [ -n "$(find "$1/CMakePresets.json" "$1"/sdkconfig* -newer "$2/build.ninja" -print -quit 2> /dev/null)" ]
}

build() {
  if stale "$1" "$2"; then
    [ "$3" != poe-iso ] || rm -f "$2/sdkconfig"
    (cd "$1" && cmake --preset "$3" -B "$2") || return 1
  fi
  cmake --build "$2"
}

TMP="$(mktemp -d "${TMPDIR:-/tmp}/esp386dx-build.XXXXXX")" || exit 1
trap 'rm -rf "$TMP"' EXIT
trap 'exit 143' TERM
rc=0
for variant in $VARIANTS; do
  source="$ROOT"
  preset=p4pc
  if [ "$variant" = radio ]; then
    source="$ROOT/../radio"
    preset=poe-iso
  fi
  if build "$source" "$ROOT/build/$variant" "$preset" > "$TMP/build.log" 2>&1; then
    printf 'ok   build    %s\n' "$variant"
  else
    printf 'FAIL build    %s\n' "$variant"
    grep -m5 -E 'error:|CMake Error|FAILED:' "$TMP/build.log" | sed "s|$ROOT/||"
    rc=1
  fi
done

[ $rc -eq 0 ] && echo "check-build passed" || echo "check-build FAILED"
exit $rc
