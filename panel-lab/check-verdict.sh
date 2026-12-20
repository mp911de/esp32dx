#!/bin/bash
set -eu
here="$(cd "$(dirname "$0")" && pwd)"
build="$here/../firmware/build/panel-lab"
mkdir -p "$build"
cc -std=gnu17 -Wall -Wextra -Werror -I "$here" -o "$build/check-verdict" "$here/check-verdict.c" "$here/main/verdict.c" "$here/main/steps.c" "$here/main/specs.c" "$here/main/packet.c"
"$build/check-verdict"
