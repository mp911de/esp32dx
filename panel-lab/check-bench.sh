#!/bin/bash
set -eu
here="$(cd "$(dirname "$0")" && pwd)"
build="$here/../firmware/build/panel-lab"
sources="${1:-$here/main}"
mkdir -p "$build"
cc -std=gnu17 -Wall -Wextra -Werror -Wshadow -fsanitize=address,undefined \
	-I "$sources" -I "$here/../firmware/components/display" -o "$build/check-bench" \
	"$here/check-bench.c" "$sources/request.c" "$sources/guard.c" "$sources/specs.c" "$sources/label.c"
"$build/check-bench" "$here"/tries/*.try
python3 "$here/check-link.py"
