#!/bin/sh
set -eu
tidy="$1"
shift
for argument do
    shift
    case "$argument" in
        -fstrict-volatile-bitfields | -fno-tree-switch-conversion | -fno-malloc-dce | -fzero-init-padding-bits=*) ;;
        *) set -- "$@" "$argument" ;;
    esac
done
exec "$tidy" "$@"
