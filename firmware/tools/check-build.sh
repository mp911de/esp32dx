#!/bin/bash
set -u
VARIANTS="p4pc p4pc+test p4pc+radio p4pc+radio+trace"
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd -P)"
ROOT="$(dirname "$HERE")"

usage() {
  echo 'Usage: check-build.sh [VARIANT]'
  echo "Default P4 variants: $VARIANTS"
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
  if (cd "$ROOT" && "$HERE/idf-run.sh" cmake --preset p4pc -B "build/$variant" &&
      "$HERE/idf-run.sh" cmake --build "build/$variant") > "$TMP/build.log" 2>&1; then
    printf 'ok   build    %s\n' "$variant"
  else
    printf 'FAIL build    %s\n' "$variant"
    grep -m5 -E 'error:|CMake Error|FAILED:' "$TMP/build.log" | sed "s|$ROOT/||"
    rc=1
  fi
done

[ $rc -eq 0 ] && echo "check-build passed" || echo "check-build FAILED"
exit $rc
