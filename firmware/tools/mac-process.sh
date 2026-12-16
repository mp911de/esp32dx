#!/bin/bash
MAC_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd -P)"
MAC_BINARY="$MAC_ROOT/build/mac/esp386dx.elf"
MAC_PID=''
MAC_BASE=''

process_ended() {
  local pid="$1" seconds="$2" what="$3" end
  end=$((SECONDS + seconds))
  while kill -0 "$pid" 2> /dev/null; do
    if [ "$SECONDS" -ge "$end" ]; then
      kill -KILL "$pid" 2> /dev/null || true
      wait "$pid" 2> /dev/null || true
      echo "FAIL $what did not end within $seconds s"
      return 1
    fi
    sleep 0.1
  done
  wait "$pid" || { echo "FAIL $what ended with status $?"; return 1; }
}

mac_stop() {
  local pid="$MAC_PID"
  [ -n "$pid" ] || return 0
  MAC_PID=''
  kill -TERM "$pid" 2> /dev/null || true
  process_ended "$pid" 10 'the Mac process'
}

mac_start() {
  local log="$1" end
  shift
  MAC_BASE=''
  env ESP386_PORT=0 "$@" "$MAC_BINARY" > "$log" 2>&1 &
  MAC_PID=$!
  end=$((SECONDS + 15))
  while [ -z "$MAC_BASE" ]; do
    MAC_BASE="$(sed -n 's/^Virtual console: \([^[:space:]]*\).*$/\1/p' "$log" | head -n 1)"
    [ -z "$MAC_BASE" ] || return 0
    if ! kill -0 "$MAC_PID" 2> /dev/null || [ "$SECONDS" -ge "$end" ]; then
      echo 'FAIL the Mac process did not announce the Virtual console'
      tail -n 20 "$log"
      return 1
    fi
    sleep 0.05
  done
}

mac_boot() {
  PYTHONPATH="$MAC_ROOT/native" python3 -c 'import sys, mac_process; mac_process.boot(sys.argv[1])' "$MAC_BASE"
}

mac_state() {
  local end=$((SECONDS + 10))
  while [ "$SECONDS" -lt "$end" ]; do
    command curl -fsS --max-time 2 "${MAC_BASE}api/v1/status" | grep -q "$1" && return 0
    sleep 0.1
  done
  echo "FAIL $2"
  return 1
}

mac_wait_log() {
  local end=$((SECONDS + 30))
  while [ "$SECONDS" -lt "$end" ]; do
    grep -q "$2" "$1" && return 0
    sleep 0.1
  done
  return 1
}
