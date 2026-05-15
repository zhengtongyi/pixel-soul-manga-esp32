#!/usr/bin/env bash
set -euo pipefail

HERMES_GATEWAY_HOST="${HERMES_GATEWAY_HOST:-127.0.0.1}"
HERMES_GATEWAY_PORT="${HERMES_GATEWAY_PORT:-8645}"
HERMES_GATEWAY_RUNTIME_DIR="${HERMES_GATEWAY_RUNTIME_DIR:-/tmp/pixel_soul_hermes}"
HERMES_GATEWAY_READY_TIMEOUT_S="${HERMES_GATEWAY_READY_TIMEOUT_S:-60}"
HERMES_PROFILE="${HERMES_PROFILE:-}"

PID_FILE="$HERMES_GATEWAY_RUNTIME_DIR/gateway_${HERMES_GATEWAY_PORT}.pid"
LOG_FILE="$HERMES_GATEWAY_RUNTIME_DIR/gateway_${HERMES_GATEWAY_PORT}.log"

is_running() {
  local pid="$1"
  [[ -n "$pid" ]] && kill -0 "$pid" 2>/dev/null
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

mkdir -p "$HERMES_GATEWAY_RUNTIME_DIR"

if is_port_ready; then
  echo "Hermes gateway already ready: host=$HERMES_GATEWAY_HOST port=$HERMES_GATEWAY_PORT"
  exit 0
fi

hermes_cmd=(hermes)
if [[ -n "$HERMES_PROFILE" ]]; then
  hermes_cmd=(hermes -p "$HERMES_PROFILE")
fi

if [[ -f "$PID_FILE" ]]; then
  existing_pid="$(cat "$PID_FILE")"
  if is_running "$existing_pid"; then
    echo "Hermes gateway pid exists but port is not ready: pid=$existing_pid port=$HERMES_GATEWAY_PORT" >&2
    exit 1
  fi
  rm -f "$PID_FILE"
fi

nohup "${hermes_cmd[@]}" gateway run --quiet --accept-hooks > "$LOG_FILE" 2>&1 < /dev/null &
pid="$!"
echo "$pid" > "$PID_FILE"

start_time="$(date +%s)"
while is_running "$pid"; do
  if is_port_ready; then
    echo "Hermes gateway ready: pid=$pid host=$HERMES_GATEWAY_HOST port=$HERMES_GATEWAY_PORT log=$LOG_FILE"
    exit 0
  fi
  now="$(date +%s)"
  if (( now - start_time >= HERMES_GATEWAY_READY_TIMEOUT_S )); then
    echo "Hermes gateway did not become ready in ${HERMES_GATEWAY_READY_TIMEOUT_S}s: pid=$pid log=$LOG_FILE" >&2
    exit 1
  fi
  sleep 1
done

echo "Hermes gateway exited before becoming ready: pid=$pid log=$LOG_FILE" >&2
exit 1
