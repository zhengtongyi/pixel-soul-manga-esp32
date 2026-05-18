#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT_DIR="$(cd "$SCRIPT_DIR/../.." && pwd)"

CLOUD_NEW_HOST="${CLOUD_NEW_HOST:-0.0.0.0}"
CLOUD_NEW_CONNECT_HOST="${CLOUD_NEW_CONNECT_HOST:-127.0.0.1}"
CLOUD_NEW_PORT="${CLOUD_NEW_PORT:-8765}"
CLOUD_NEW_RUNTIME_DIR="${CLOUD_NEW_RUNTIME_DIR:-/tmp/pixel_soul_cloud_new}"
CLOUD_NEW_READY_TIMEOUT_S="${CLOUD_NEW_READY_TIMEOUT_S:-300}"
CLOUD_NEW_STOP_TIMEOUT_S="${CLOUD_NEW_STOP_TIMEOUT_S:-20}"
CLOUD_NEW_REQUIRED_WSL="${CLOUD_NEW_REQUIRED_WSL:-Ubuntu-24.04-PIXEL}"
DEFAULT_CLOUD_NEW_PYTHON="/root/pixel_soul_asr_bench_venv/bin/python"
if [[ -z "${CLOUD_NEW_PYTHON:-}" ]]; then
  if [[ -x "$DEFAULT_CLOUD_NEW_PYTHON" ]]; then
    CLOUD_NEW_PYTHON="$DEFAULT_CLOUD_NEW_PYTHON"
  else
    CLOUD_NEW_PYTHON="python3"
  fi
fi
export CLOUD_NEW_HOST CLOUD_NEW_PORT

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

stop_server_pid() {
  local pid="$1"
  local started now
  if ! is_running "$pid"; then
    return
  fi
  if ! is_cloud_new_server_process "$pid"; then
    echo "Refusing to stop pid=$pid because it does not look like cloud_new server" >&2
    return 1
  fi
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
  wait "$pid" 2>/dev/null || true
}

cleanup() {
  local code="$?"
  trap - EXIT INT TERM
  set +e
  if [[ -f "$PID_FILE" ]]; then
    pid="$(cat "$PID_FILE")"
    stop_server_pid "$pid"
    rm -f "$PID_FILE"
  fi
  bash "$SCRIPT_DIR/stop_gpt_sovits_api.sh"
  bash "$SCRIPT_DIR/stop_hermes_gateway.sh"
  exit "$code"
}

require_pixel_wsl
mkdir -p "$CLOUD_NEW_RUNTIME_DIR"

if [[ -f "$PID_FILE" ]]; then
  existing_pid="$(cat "$PID_FILE")"
  if is_running "$existing_pid" && is_cloud_new_server_process "$existing_pid"; then
    if is_port_ready; then
      echo "cloud_new server already running: pid=$existing_pid host=$CLOUD_NEW_CONNECT_HOST port=$CLOUD_NEW_PORT" >&2
      exit 1
    fi
    stop_server_pid "$existing_pid"
  fi
  rm -f "$PID_FILE"
fi

if is_port_ready; then
  echo "cloud_new server port already in use: $CLOUD_NEW_CONNECT_HOST:$CLOUD_NEW_PORT" >&2
  exit 1
fi

bash "$SCRIPT_DIR/start_hermes_gateway.sh"
bash "$SCRIPT_DIR/start_gpt_sovits_api.sh"

trap cleanup EXIT
trap 'exit 130' INT
trap 'exit 143' TERM

cd "$ROOT_DIR"
echo "cloud_new python: $CLOUD_NEW_PYTHON"
"$CLOUD_NEW_PYTHON" -m cloud_new.app.server &
server_pid="$!"
echo "$server_pid" > "$PID_FILE"

started="$(date +%s)"
while is_running "$server_pid"; do
  if is_port_ready; then
    echo "cloud_new server ready: pid=$server_pid host=$CLOUD_NEW_HOST port=$CLOUD_NEW_PORT"
    wait "$server_pid"
    exit "$?"
  fi
  now="$(date +%s)"
  if (( now - started >= CLOUD_NEW_READY_TIMEOUT_S )); then
    echo "cloud_new server did not become ready in ${CLOUD_NEW_READY_TIMEOUT_S}s: pid=$server_pid" >&2
    exit 1
  fi
  sleep 1
done

echo "cloud_new server exited before becoming ready: pid=$server_pid" >&2
exit 1
