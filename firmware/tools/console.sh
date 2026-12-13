#!/bin/bash
set -eu
port="${ESPPORT:-}"
waited=0
while [ -z "$port" ]; do
  port="$(find /dev -maxdepth 1 -name 'cu.usbmodem*' | head -n 1)"
  [ -n "$port" ] && break
  [ "$waited" -eq 0 ] && echo 'Waiting for the board on USB. Ctrl+C stops.'
  waited=1
  sleep 0.2
done
echo "Debug console on $port. Ctrl+A, then Ctrl+X leaves."
exec picocom --quiet --baud 115200 --imap lfcrlf "$port" < /dev/tty
