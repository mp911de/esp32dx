#!/bin/bash
set -eu

if [[ $# -lt 2 ]]; then
    echo "Usage: $0 PASS INPUT-TOOL [--broken] [CBMC-FLAG...]" >&2
    exit 2
fi
lisa=$(cd "$(dirname "$0")/.." && pwd)
name=$1
tool=$2
shift 2
spoil=()
if [[ $# -gt 0 && $1 == --broken ]]; then
    spoil=(broken)
    shift
fi
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

"$tool" "$name" "$lisa/fixtures/$name.in.ir" "${spoil[@]}" > "$work/input.h"

solver=()
if grep -q 'sem_mul(' "$work/input.h"; then
    solver=(--z3)
fi
cbmc "${solver[@]}" --no-standard-checks -I"$work" -I"$lisa" -I"$lisa/../ir" "$lisa/proofs/validate.c" \
    --unwind 64 --unwinding-assertions "$@"
