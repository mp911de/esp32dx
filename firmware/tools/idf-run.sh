#!/bin/bash
set -eu
[ "$#" -gt 0 ] || { echo 'Usage: idf-run.sh COMMAND [ARGUMENT...]'; exit 2; }
IDF_ACTIVATE="${IDF_ACTIVATE:-$HOME/.espressif/tools/activate_idf_v6.1.sh}"
if [ -z "${IDF_PATH:-}" ] && [ -f "$IDF_ACTIVATE" ]; then
  while IFS='=' read -r key value; do
    case "$key" in
      PATH) export PATH="$value:$PATH" ;;
      SYSTEM_PATH) ;;
      *) export "$key=$value" ;;
    esac
  done < <(sh "$IDF_ACTIVATE" -e)
fi
exec "$@"
