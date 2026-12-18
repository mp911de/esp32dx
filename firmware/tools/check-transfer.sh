#!/bin/bash
set -eu
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd -P)"
ROOT="$(dirname "$HERE")"
trap 'if [ $? -eq 0 ]; then echo "check-transfer passed"; else echo "check-transfer FAILED"; exit 1; fi' EXIT

[ "$#" -eq 0 ] || { echo 'Usage: check-transfer.sh'; exit 2; }
python3 "$ROOT/native/transfer-check.py" "$ROOT/build/mac/esp386dx.elf" "$ROOT/build/transfer"
