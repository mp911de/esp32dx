#!/bin/bash
set -eu

cd "$(dirname "$0")/.."
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

if [[ $# == 1 && $1 == rep ]]; then
    touch "$work/aot_cfg.h"
    cbmc -I"$work" -Iruntime tests/formal-rep.c --unwind 2 --unwinding-assertions \
        --verbosity 4 --trace --compact-trace > "$work/proof" || { cat "$work/proof" >&2; exit 1; }
    grep '^\[main.assertion.*aot_rep_overlaps.*SUCCESS' "$work/proof"
    grep '^VERIFICATION SUCCESSFUL' "$work/proof"
    exit 0
fi
if [[ $# != 0 ]]; then
    echo "Usage: $0 [rep]" >&2
    exit 2
fi

prove() {
    cbmc -Ilisa tests/formal.c "$1" --unwind 2 \
        --unwindset __builtin___vsnprintf_chk.0:129,__builtin___vsnprintf_chk.1:129 \
        --unwinding-assertions --verbosity 4 --trace --compact-trace
}

sed 's/b->next = moved(b->next, delta);/b->next = moved(b->next, 0);/' lisa/ir.c > "$work/ir.c"
status=0
prove "$work/ir.c" > "$work/mutant" || status=$?
if [[ $status != 10 ]] || ! grep -q 'block.next >> 16.*: FAILURE' "$work/mutant"; then
    cat "$work/mutant" >&2
    echo "Expected CBMC to catch the unrelocated successor" >&2
    exit 1
fi
echo "Caught unrelocated successor"
awk '/: (source|target|relative|ip|next)=/ {print $2}' "$work/mutant"
prove lisa/ir.c > "$work/proof" || { cat "$work/proof" >&2; exit 1; }
grep '^\[main.assertion' "$work/proof"
grep '^VERIFICATION SUCCESSFUL' "$work/proof"
