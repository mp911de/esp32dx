#!/bin/bash
set -eu
: "${QEMU:?QEMU 8.0.5 source tree}" "${VENV:?Python venv with meson}"
cd "$QEMU"
PATH=$VENV/bin:$PATH ./configure --target-list=i386-softmmu --meson="$VENV/bin/meson" --disable-docs --disable-tools --disable-guest-agent --disable-sdl --disable-gtk --disable-gio --disable-dbus-display --disable-libusb --disable-png --disable-auth-pam --disable-vnc --disable-curses --disable-hvf --disable-slirp --disable-vmnet --disable-werror --disable-capstone --disable-gnutls --disable-nettle --disable-gcrypt --disable-curl --disable-libssh --disable-zstd --disable-bzip2 --disable-lzo --disable-snappy --disable-coreaudio --disable-plugins --with-git-submodules=ignore
