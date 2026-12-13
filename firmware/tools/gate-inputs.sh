#!/bin/bash
set -eu -o pipefail
usage() { echo 'Usage: gate-inputs.sh seal BUILD_FOLDER [--unavailable FILE]... -- COMMAND... | unseal BUILD_FOLDER'; exit 2; }
[ "$#" -ge 2 ] || usage
ACTION="$1"
BUILD="$2"
shift 2
mkdir -p "$BUILD"
BUILD="$(cd "$BUILD" && pwd -P)"
SEALED="$BUILD/sealed-inputs.txt"
unseal() {
  [ -f "$SEALED" ] || return 0
  while IFS= read -r file; do
    [ ! -e "$BUILD/$file" ] || chmod u+w "$BUILD/$file"
  done < "$SEALED"
}
case "$ACTION" in
  unseal) [ "$#" -eq 0 ] || usage; unseal; echo "Unsealed the Guest images in $BUILD"; exit 0 ;;
  seal) ;;
  *) usage ;;
esac
UNAVAILABLE=()
while [ "$#" -gt 0 ] && [ "$1" != -- ]; do
  [ "$1" = --unavailable ] && [ "$#" -ge 2 ] || usage
  UNAVAILABLE+=("$2")
  shift 2
done
[ "$#" -ge 2 ] || usage
shift
unseal
MARK="$BUILD/sealed-inputs.mark"
touch "$MARK"
LOG="$BUILD/sealed-inputs.log"
rc=0
"$@" 2>&1 | tee "$LOG" || rc=$?
if [ "$rc" -ne 0 ]; then
  failed="$(grep -c '^FAILED: ' "$LOG" || true)"
  absent="$(grep -Ec '^ *(ValueError: )?(Missing local input|SHA-256 mismatch for) ' "$LOG" || true)"
  while IFS= read -r file; do
    case " ${UNAVAILABLE[*]-} " in *" $file "*) ;; *) echo "FAIL $file is unavailable but was not known as unavailable"; exit 1 ;; esac
  done < <(sed -n -E -e 's/^ *(ValueError: )?Missing local input ([^ ]*)\. .*/\2/p' -e 's/^ *(ValueError: )?SHA-256 mismatch for ([^ ]*) in.*/\2/p' "$LOG" | sort -u)
  [ "${#UNAVAILABLE[@]}" -gt 0 ] && [ "$failed" -gt 0 ] && [ "$failed" -eq "$absent" ] || exit "$rc"
  echo "Built every input except those of the unavailable media: ${UNAVAILABLE[*]}"
fi
{
  [ ! -f "$SEALED" ] || cat "$SEALED"
  (cd "$BUILD" && find . -type f -newer "$MARK" \( -name '*.img' -o -name '*.iso' \) | sed 's|^\./||')
} | sort -u > "$SEALED.new"
mv "$SEALED.new" "$SEALED"
while IFS= read -r file; do
  [ ! -e "$BUILD/$file" ] || chmod a-w "$BUILD/$file"
done < "$SEALED"
echo "Sealed $(wc -l < "$SEALED" | tr -d ' ') Guest images read-only in $BUILD"
