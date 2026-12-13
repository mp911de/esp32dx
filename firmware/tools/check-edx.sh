#!/bin/bash
set -eu
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd -P)"
[ "$#" -eq 0 ] || { echo 'Usage: check-edx.sh'; exit 2; }
exec python3 -IB "$ROOT/../edx/tests/mac.py"
