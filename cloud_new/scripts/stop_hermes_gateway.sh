#!/usr/bin/env bash
set -euo pipefail

HERMES_PROFILE="${HERMES_PROFILE:-deepseek-v4-flash}"
HERMES_GATEWAY_HOST="${HERMES_GATEWAY_HOST:-127.0.0.1}"
HERMES_GATEWAY_PORT="${HERMES_GATEWAY_PORT:-8645}"
HERMES_GATEWAY_RUNTIME_DIR="${HERMES_GATEWAY_RUNTIME_DIR:-/tmp/pixel_soul_hermes}"
HERMES_GATEWAY_STOP_TIMEOUT_S="${HERMES_GATEWAY_STOP_TIMEOUT_S:-30}"

PID_FILE="$HERMES_GATEWAY_RUNTIME_DIR/gateway_${HERMES_GATEWAY_PORT}.pid"

is_running() {
  local pid="$1"
  [[ -n "$pid" ]] && kill -0 "$pid" 2>/dev/null
}

cmdline_of() {
  local pid="$1"
  tr '\0' ' ' < "/proc/$pid/cmdline" 2>/dev/null || true
}

is_hermes_gateway_process() {
  local pid="$1"
  local cmdline
  cmdline="$(cmdline_of "$pid")"
  [[ "$cmdline" == *"hermes"* && "$cmdline" == *"gateway"* && "$cmdline" == *"run"* && "$cmdline" == *"$HERMES_PROFILE"* ]]
}

find_hermes_gateway_pids() {
  local path pid
  for path in /proc/[0-9]*; do
    pid="${path##*/}"
    if is_running "$pid" && is_hermes_gateway_process "$pid"; then
      echo "$pid"
    fi
  done
}

is_port_ready() {
  python3 - "$HERMES_GATEWAY_HOST" "$HERMES_GATEWAY_PORT" <<'PY'
import socket
import sys

host = sys.argv[1]
port = int(sys.argv[2])
sock = socket.socket()
sock.settimeout(1.0)
try:
    raise SystemExit(0 if sock.connect_ex((host, port)) == 0 else 1)
finally:
    sock.close()
PY
}

terminate_pid() {
  local pid="$1"
  local started now
  kill "$pid" 2>/dev/null || true
  started="$(date +%s)"
  while is_running "$pid"; do
    now="$(date +%s)"
    if (( now - started >= HERMES_GATEWAY_STOP_TIMEOUT_S )); then
      kill -9 "$pid" 2>/dev/null || true
      break
    fi
    sleep 1
  done
}

stopped=0
if [[ -f "$PID_FILE" ]]; then
  pid="$(cat "$PID_FILE")"
  if is_running "$pid"; then
    if ! is_hermes_gateway_process "$pid"; then
      echo "Refusing to stop pid=$pid because it does not look like Hermes gateway profile=$HERMES_PROFILE" >&2
      exit 1
    fi
    terminate_pid "$pid"
    stopped=1
  fi
  rm -f "$PID_FILE"
fi

if (( stopped == 0 )); then
  mapfile -t pids < <(find_hermes_gateway_pids)
  for pid in "${pids[@]}"; do
    terminate_pid "$pid"
    stopped=1
  done
fi

if is_port_ready; then
  echo "Hermes gateway port is still open after stop attempt: $HERMES_GATEWAY_HOST:$HERMES_GATEWAY_PORT" >&2
  exit 1
fi

if (( stopped == 1 )); then
  echo "Hermes gateway stopped: host=$HERMES_GATEWAY_HOST port=$HERMES_GATEWAY_PORT profile=$HERMES_PROFILE"
else
  echo "Hermes gateway already stopped: host=$HERMES_GATEWAY_HOST port=$HERMES_GATEWAY_PORT profile=$HERMES_PROFILE"
fi
