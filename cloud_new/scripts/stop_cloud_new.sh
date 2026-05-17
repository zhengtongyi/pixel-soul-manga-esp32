#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

CLOUD_NEW_CONNECT_HOST="${CLOUD_NEW_CONNECT_HOST:-127.0.0.1}"
CLOUD_NEW_PORT="${CLOUD_NEW_PORT:-8765}"
CLOUD_NEW_RUNTIME_DIR="${CLOUD_NEW_RUNTIME_DIR:-/tmp/pixel_soul_cloud_new}"
CLOUD_NEW_STOP_TIMEOUT_S="${CLOUD_NEW_STOP_TIMEOUT_S:-20}"
CLOUD_NEW_REQUIRED_WSL="${CLOUD_NEW_REQUIRED_WSL:-Ubuntu-24.04-PIXEL}"

PID_FILE="$CLOUD_NEW_RUNTIME_DIR/server_${CLOUD_NEW_PORT}.pid"

is_running() {
  local pid="$1"
  [[ -n "$pid" ]] && kill -0 "$pid" 2>/dev/null
}

cmdline_of() {
  local pid="$1"
  tr '\0' ' ' < "/proc/$pid/cmdline" 2>/dev/null || true
}

is_cloud_new_server_process() {
  local pid="$1"
  local cmdline
  cmdline="$(cmdline_of "$pid")"
  [[ "$cmdline" == *"python"* && "$cmdline" == *"cloud_new.app.server"* ]]
}

find_cloud_new_server_pids() {
  local path pid
  for path in /proc/[0-9]*; do
    pid="${path##*/}"
    if is_running "$pid" && is_cloud_new_server_process "$pid"; then
      echo "$pid"
    fi
  done
}

is_port_ready() {
  python3 - "$CLOUD_NEW_CONNECT_HOST" "$CLOUD_NEW_PORT" <<'PY'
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

require_pixel_wsl() {
  if [[ "${PIXEL_SOUL_SKIP_WSL_CHECK:-0}" == "1" ]]; then
    return
  fi
  if [[ "${WSL_DISTRO_NAME:-}" != "$CLOUD_NEW_REQUIRED_WSL" ]]; then
    echo "This script must run inside WSL distro $CLOUD_NEW_REQUIRED_WSL. Current WSL_DISTRO_NAME=${WSL_DISTRO_NAME:-unknown}" >&2
    echo "Set PIXEL_SOUL_SKIP_WSL_CHECK=1 to bypass this check." >&2
    exit 1
  fi
}

terminate_pid() {
  local pid="$1"
  local started now
  kill "$pid" 2>/dev/null || true
  started="$(date +%s)"
  while is_running "$pid"; do
    now="$(date +%s)"
    if (( now - started >= CLOUD_NEW_STOP_TIMEOUT_S )); then
      kill -9 "$pid" 2>/dev/null || true
      break
    fi
    sleep 1
  done
}

stop_server() {
  local stopped=0
  if [[ -f "$PID_FILE" ]]; then
    pid="$(cat "$PID_FILE")"
    if is_running "$pid"; then
      if ! is_cloud_new_server_process "$pid"; then
        echo "Refusing to stop pid=$pid because it does not look like cloud_new server" >&2
        return 1
      fi
      terminate_pid "$pid"
      stopped=1
    fi
    rm -f "$PID_FILE"
  fi

  if (( stopped == 0 )); then
    mapfile -t pids < <(find_cloud_new_server_pids)
    for pid in "${pids[@]}"; do
      terminate_pid "$pid"
      stopped=1
    done
  fi

  if is_port_ready; then
    echo "cloud_new server port is still open after stop attempt: $CLOUD_NEW_CONNECT_HOST:$CLOUD_NEW_PORT" >&2
    return 1
  fi

  if (( stopped == 1 )); then
    echo "cloud_new server stopped: host=$CLOUD_NEW_CONNECT_HOST port=$CLOUD_NEW_PORT"
  else
    echo "cloud_new server already stopped: host=$CLOUD_NEW_CONNECT_HOST port=$CLOUD_NEW_PORT"
  fi
}

require_pixel_wsl

status=0
stop_server || status=1
bash "$SCRIPT_DIR/stop_gpt_sovits_api.sh" || status=1
bash "$SCRIPT_DIR/stop_hermes_gateway.sh" || status=1
exit "$status"
