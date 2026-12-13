#!/bin/bash
MAC_PID=''
MAC_BASE=''

process_ended() {
  local pid=$1 seconds=$2 what=$3 status=0
  for _ in $(seq "$((seconds * 10))"); do
    if ! kill -0 "$pid" 2>/dev/null; then
      wait "$pid" 2>/dev/null || status=$?
      return "$status"
    fi
    sleep 0.1
  done
  kill -KILL "$pid" 2>/dev/null || true
  wait "$pid" 2>/dev/null || true
  echo "FAIL $what did not end within $seconds s"
  return 124
}

mac_start() {
  local log=$1
  shift
  : > "$log"
  env ESP386_PORT=0 "$@" "$ROOT/build/mac/esp386dx.elf" >> "$log" 2>&1 &
  MAC_PID=$!
  for _ in $(seq 100); do
    grep -q '^Virtual console: ' "$log" && break
    kill -0 "$MAC_PID" 2>/dev/null || break
    sleep 0.1
  done
  MAC_BASE="$(sed -n 's/^Virtual console: //p' "$log")"
  if [ -z "$MAC_BASE" ]; then
    echo 'FAIL the Mac process did not announce the Virtual console within 10 s'
    cat "$log"
    return 1
  fi
}

mac_stop() {
  [ -n "$MAC_PID" ] || return 0
  local pid=$MAC_PID status=0
  MAC_PID=''
  kill -TERM "$pid" 2>/dev/null || true
  process_ended "$pid" 10 'the Mac process after TERM' || status=$?
  [ "$status" -ne 124 ] || return 1
  if [ "$status" -ne 0 ]; then
    echo "FAIL the Mac process ended with status $status after TERM, not cleanly"
    return 1
  fi
}

mac_state() {
  local status
  for _ in $(seq 200); do
    status="$(curl -fsS --max-time 2 "${MAC_BASE}api/v1/status" 2>/dev/null || true)"
    case "$status" in *"$1"*) return 0 ;; esac
    sleep 0.05
  done
  echo "FAIL the Guest status never showed $1 within 10 s: $2"
  return 1
}

mac_boot() {
  mac_state '"state":"preboot"' 'the Pre-boot screen did not appear'
  curl -fsS --max-time 2 -X POST "${MAC_BASE}api/v1/input/keys?codes=15,-15" > /dev/null
  mac_state '"counting":false' 'Tab did not stop the countdown'
  curl -fsS --max-time 2 -X POST "${MAC_BASE}api/v1/input/keys?codes=28,-28" > /dev/null
  mac_state '"state":"running"' 'Enter did not start the Guest'
  echo 'ok   Enter on the Pre-boot screen started the Guest'
}
