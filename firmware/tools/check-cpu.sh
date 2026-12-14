#!/bin/bash
set -eu
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd -P)"
ROOT="$(dirname "$HERE")"

[ "$#" -eq 0 ] || { echo 'Usage: check-cpu.sh'; exit 2; }
cd "$ROOT"
python3 "$ROOT/native/check-cpu.py"
