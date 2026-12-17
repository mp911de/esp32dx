#!/bin/bash
: "${WORK:?work directory}" "${FW:?firmware tree with machine-translated-sources.diff and tiny386 patches 0027-0037}"
R=$(cd "$(dirname "$0")/../runtime" && pwd)
n=$1; shift
OUT=${OUT:-$WORK/out}
: "${IDF_PYTHON_ENV_PATH:?activate ESP-IDF 6.1 first}"
export IDF_COMPONENT_MANAGER=0
mkdir -p "$WORK/native-src" "$WORK/img"; rsync -a --delete --checksum "$OUT/" "$R/" "$WORK/native-src/"
cd "$FW" || exit 2
cmake -S . -B "build/$n" -G Ninja -DIDF_TARGET=esp32p4 -DIDF_TOOLCHAIN=gcc -DESP386_BOARD_CONFIG=sdkconfig.board.p4pc -DESP386_MODE_CONFIG=sdkconfig.radio -DESP386_RADIO=ON -DPYTHON="$IDF_PYTHON_ENV_PATH/bin/python" -DSDKCONFIG="$PWD/build/$n/sdkconfig" -DESP386_TRANSLATED="$WORK/native-src" "$@" || { echo "STEP FAILED configure $n"; exit 3; }
cmake --build "build/$n" || { echo "STEP FAILED build $n"; exit 4; }
{ cp "build/$n/esp386dx.bin" "$WORK/img/$n.bin" && cp "build/$n/esp386dx.elf" "$WORK/img/$n.elf"; } || { echo "STEP FAILED image $n"; exit 5; }
ls -la "$WORK/img/$n.bin"; echo "STEP done $n"
