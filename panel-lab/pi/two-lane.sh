#!/usr/bin/env bash
set -euo pipefail

here=$(cd "$(dirname "$0")" && pwd)
name=panel-ilitek-ili79600a
kernel=$(uname -r)
target=/lib/modules/$kernel/updates/two-lane/$name.ko
options=/etc/modprobe.d/two-lane.conf

usage() {
	echo "usage: $0 install 4|2 [pixel clock in kHz, default 166666]"
	echo "       $0 report"
	echo "       $0 undo"
	exit 2
}

refresh() {
	sudo depmod "$kernel"
	if command -v update-initramfs > /dev/null; then
		sudo update-initramfs -u -k "$kernel"
	fi
}

install_module() {
	local lanes=$1 clock=$2 work branch
	[[ $lanes == 2 || $lanes == 4 ]] || usage
	if ! [[ $clock =~ ^[0-9]{6}$ ]] || ((clock < 125000 || clock > 166666)); then
		echo "clock must be 125000 to 166666"
		exit 2
	fi
	[[ -d /lib/modules/$kernel/build ]] || {
		echo "kernel headers missing, run: sudo apt install linux-headers-rpi-2712"
		exit 1
	}
	work=$(mktemp -d)
	branch=rpi-$(cut -d. -f1-2 <<< "$kernel").y
	curl -sSfL -o "$work/$name.c" \
		"https://raw.githubusercontent.com/raspberrypi/linux/$branch/drivers/gpu/drm/panel/$name.c"
	patch -d "$work" -p1 < "$here/two-lane.patch"
	echo "obj-m := $name.o" > "$work/Makefile"
	make -C "/lib/modules/$kernel/build" M="$work" modules
	sudo install -D -m 644 "$work/$name.ko" "$target"
	echo "options ${name//-/_} lanes=$lanes clock_khz=$clock" | sudo tee "$options"
	refresh
	echo "Installed. Reboot, look at the display, then run: $0 report"
}

report() {
	echo "kernel $kernel"
	cat "$options" 2> /dev/null || echo "two-lane test not installed"
	modinfo -n "$name"
	sudo dmesg | grep -iE 'two-lane test|rp1dsi|ili79600|dsi.*(error|fail)' || true
	for dsi in /sys/class/drm/card*-DSI-*; do
		echo "$dsi $(cat "$dsi/status") $(cat "$dsi/enabled") $(head -1 "$dsi/modes")"
	done
}

undo() {
	sudo rm -f "$target" "$options"
	refresh
	echo "Removed. Reboot to get the stock driver back."
}

case ${1:-} in
	install)
		(($# == 2 || $# == 3)) || usage
		install_module "$2" "${3:-166666}"
		;;
	report) report ;;
	undo) undo ;;
	*) usage ;;
esac
