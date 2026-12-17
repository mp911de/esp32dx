#!/bin/bash
: "${WORK:?work directory}"
Q=$(cd "$(dirname "$0")" && pwd)
b=$1; n=$2; shift 2
"$Q/run.sh" "$b" "$n" "$WORK/pf/pf.img" --after-line 'C:\>' --type $'pftest\r' --expect 'PFTEST DONE' --timeout 60 "$@"
