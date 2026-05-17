#!/usr/bin/env bash
set -euo pipefail

GPT_SOVITS_ROOT="${GPT_SOVITS_ROOT:-$HOME/ai/GPT-SoVITS}"
GPT_SOVITS_HOST="${GPT_SOVITS_HOST:-127.0.0.1}"
GPT_SOVITS_PORT="${GPT_SOVITS_PORT:-9880}"
GPT_SOVITS_RUNTIME_DIR="${GPT_SOVITS_RUNTIME_DIR:-/tmp/pixel_soul_gpt_sovits}"
GPT_SOVITS_STOP_TIMEOUT_S="${GPT_SOVITS_STOP_TIMEOUT_S:-30}"

PID_FILE="$GPT_SOVITS_RUNTIME_DIR/api_${GPT_SOVITS_PORT}.pid"

is_running() {
  local pid="$1"
  [[ -n "$pid" ]] && kill -0 "$pid" 2>/dev/null
}

cmdline_of() {
  local pid="$1"
  tr '\0' ' ' < "/proc/$pid/cmdline" 2>/dev/null || true
}

is_gpt_sovits_api_process() {
  local pid="$1"
  local cmdline
  cmdline="$(cmdline_of "$pid")"
  [[ "$cmdline" == *"api.py"* && "$cmdline" == *"$GPT_SOVITS_PORT"* && "$cmdline" == *"$GPT_SOVITS_ROOT"* ]]
}

find_gpt_sovits_api_pids() {
  local path pid
  for path in /proc/[0-9]*; do
    pid="${path##*/}"
    if is_running "$pid" && is_gpt_sovits_api_process "$pid"; then
      echo "$pid"
    fi
  done
}

is_port_ready() {
  python3 - "$GPT_SOVITS_HOST" "$GPT_SOVITS_PORT" <<'PY'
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
    if (( now - started >= GPT_SOVITS_STOP_TIMEOUT_S )); then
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
    if ! is_gpt_sovits_api_process "$pid"; then
      echo "Refusing to stop pid=$pid because it does not look like GPT-SoVITS API port=$GPT_SOVITS_PORT" >&2
      exit 1
    fi
    terminate_pid "$pid"
    stopped=1
  fi
  rm -f "$PID_FILE"
fi

if (( stopped == 0 )); then
  mapfile -t pids < <(find_gpt_sovits_api_pids)
  for pid in "${pids[@]}"; do
    terminate_pid "$pid"
    stopped=1
  done
fi

if is_port_ready; then
  echo "GPT-SoVITS API port is still open after stop attempt: $GPT_SOVITS_HOST:$GPT_SOVITS_PORT" >&2
  exit 1
fi

if (( stopped == 1 )); then
  echo "GPT-SoVITS API stopped: host=$GPT_SOVITS_HOST port=$GPT_SOVITS_PORT"
else
  echo "GPT-SoVITS API already stopped: host=$GPT_SOVITS_HOST port=$GPT_SOVITS_PORT"
fi
