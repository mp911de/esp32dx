#!/bin/sh
set -eu
tidy="$1"
shift
for argument do
    shift
    case "$argument" in
        -fno-merge-constants | -fstrict-volatile-bitfields | -fno-tree-switch-conversion | -fno-malloc-dce | -fno-shrink-wrap | -fzero-init-padding-bits=*) ;;
        *) set -- "$@" "$argument" ;;
    esac
done
exec "$tidy" "$@"
