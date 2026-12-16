#!/bin/bash
set -eu
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd -P)"
[ "$#" -le 1 ] || { echo 'Usage: check-sync.sh [HOST[:PORT]]'; exit 2; }
trap 'exit 143' TERM
python3 "$ROOT/native/sync-check.py" "$ROOT/build/native" "$ROOT/build/sync" "$@"
echo 'check-sync passed'
