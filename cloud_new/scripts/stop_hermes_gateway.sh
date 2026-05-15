#!/usr/bin/env bash
set -euo pipefail

HERMES_GATEWAY_PORT="${HERMES_GATEWAY_PORT:-8645}"
HERMES_GATEWAY_RUNTIME_DIR="${HERMES_GATEWAY_RUNTIME_DIR:-/tmp/pixel_soul_hermes}"
HERMES_GATEWAY_STOP_TIMEOUT_S="${HERMES_GATEWAY_STOP_TIMEOUT_S:-30}"
HERMES_PROFILE="${HERMES_PROFILE:-}"

PID_FILE="$HERMES_GATEWAY_RUNTIME_DIR/gateway_${HERMES_GATEWAY_PORT}.pid"

if [[ -n "$HERMES_PROFILE" ]]; then
  hermes -p "$HERMES_PROFILE" gateway stop
  exit 0
fi

is_running() {
  local pid="$1"
  [[ -n "$pid" ]] && kill -0 "$pid" 2>/dev/null
}

is_hermes_gateway_process() {
  local pid="$1"
  local cmdline
  cmdline="$(tr '\0' ' ' < "/proc/$pid/cmdline" 2>/dev/null || true)"
  [[ "$cmdline" == *"hermes"* && "$cmdline" == *"gateway"* && "$cmdline" == *"run"* && "$cmdline" == *"$HERMES_GATEWAY_PORT"* ]]
}

if [[ ! -f "$PID_FILE" ]]; then
  echo "Hermes gateway pid file not found: $PID_FILE"
  exit 0
fi

pid="$(cat "$PID_FILE")"
if ! is_running "$pid"; then
  rm -f "$PID_FILE"
  echo "Hermes gateway already stopped: pid=$pid"
  exit 0
fi

if ! is_hermes_gateway_process "$pid"; then
  echo "Refusing to stop pid=$pid because it does not look like Hermes gateway on port $HERMES_GATEWAY_PORT" >&2
  exit 1
fi

kill "$pid"
start_time="$(date +%s)"
while is_running "$pid"; do
  now="$(date +%s)"
  if (( now - start_time >= HERMES_GATEWAY_STOP_TIMEOUT_S )); then
    kill -9 "$pid" 2>/dev/null || true
    break
  fi
  sleep 1
done

rm -f "$PID_FILE"
echo "Hermes gateway stopped: pid=$pid port=$HERMES_GATEWAY_PORT"
