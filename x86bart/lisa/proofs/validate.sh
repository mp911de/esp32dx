#!/bin/bash
set -eu

if [[ $# -lt 3 ]]; then
    echo "Usage: $0 PASS INPUT-TOOL RESULTS [--broken] [CBMC-FLAG...]" >&2
    exit 2
fi
lisa=$(cd "$(dirname "$0")/.." && pwd)
name=$1
tool=$2
results=$3
shift 3
broken=()
if [[ $# -gt 0 && $1 == --broken ]]; then
    broken=(broken)
    shift
fi
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

"$tool" "$name" "$lisa/fixtures/$name.in.ir" "${broken[@]}" > "$work/input.h"
solver=()
if grep -q 'sem_mul(' "$work/input.h"; then
    solver=(--z3)
elif ! grep -qx '#define INPUT_STEPS 1' "$work/input.h"; then
    solver=(--sat-solver cadical)
fi
options=("${solver[@]}" --no-standard-checks --unwind 64 --unwinding-assertions "$@")

key=$({ cbmc --version; echo "${options[@]}"
    cat "$work/input.h" "$lisa"/proofs/validate.c "$lisa"/proofs/*.h "$lisa"/*.h "$lisa"/../ir/*.h; } | shasum -a 256)
result=$results/${key%% *}
if [[ ! -f $result ]]; then
    status=0
    cbmc "${options[@]}" -I"$work" -I"$lisa" -I"$lisa/../ir" "$lisa/proofs/validate.c" > "$work/result" 2>&1 || status=$?
    if [[ $status != 0 && $status != 10 ]]; then
        cat "$work/result"
        exit "$status"
    fi
    echo "$status" >> "$work/result"
    mkdir -p "$results"
    mv "$work/result" "$result"
fi
sed '$d' "$result"
exit "$(tail -n 1 "$result")"
