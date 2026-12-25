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
    rm -f "$ROOT/build/radio/sdkconfig"
  fi
  if (cd "$source" && "$HERE/idf-run.sh" cmake --preset "$preset" -B "$ROOT/build/$variant" &&
      "$HERE/idf-run.sh" cmake --build "$ROOT/build/$variant") > "$TMP/build.log" 2>&1; then
    printf 'ok   build    %s\n' "$variant"
  else
    printf 'FAIL build    %s\n' "$variant"
    grep -m5 -E 'error:|CMake Error|FAILED:' "$TMP/build.log" | sed "s|$ROOT/||"
    rc=1
  fi
done

[ $rc -eq 0 ] && echo "check-build passed" || echo "check-build FAILED"
exit $rc
