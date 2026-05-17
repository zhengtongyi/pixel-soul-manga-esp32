#!/usr/bin/env bash
set -euo pipefail

GPT_SOVITS_ROOT="${GPT_SOVITS_ROOT:-$HOME/ai/GPT-SoVITS}"
GPT_SOVITS_PYTHON="${GPT_SOVITS_PYTHON:-$HOME/miniconda3/envs/gpt-sovits/bin/python}"
GPT_SOVITS_HOST="${GPT_SOVITS_HOST:-127.0.0.1}"
GPT_SOVITS_PORT="${GPT_SOVITS_PORT:-9880}"
GPT_SOVITS_GPT_PATH="${GPT_SOVITS_GPT_PATH:-GPT_SoVITS/pretrained_models/s1v3.ckpt}"
GPT_SOVITS_SOVITS_PATH="${GPT_SOVITS_SOVITS_PATH:-GPT_SoVITS/pretrained_models/v2Pro/s2Gv2ProPlus.pth}"
GPT_SOVITS_STREAM_MODE="${GPT_SOVITS_STREAM_MODE:-close}"
GPT_SOVITS_MEDIA_TYPE="${GPT_SOVITS_MEDIA_TYPE:-wav}"
GPT_SOVITS_SUB_TYPE="${GPT_SOVITS_SUB_TYPE:-int16}"
GPT_SOVITS_RUNTIME_DIR="${GPT_SOVITS_RUNTIME_DIR:-/tmp/pixel_soul_gpt_sovits}"
GPT_SOVITS_READY_TIMEOUT_S="${GPT_SOVITS_READY_TIMEOUT_S:-240}"
GPT_SOVITS_STOP_TIMEOUT_S="${GPT_SOVITS_STOP_TIMEOUT_S:-20}"
GPT_SOVITS_NPP_LIB="${GPT_SOVITS_NPP_LIB:-$HOME/miniconda3/envs/gpt-sovits/lib/python3.10/site-packages/nvidia/npp/lib}"

PID_FILE="$GPT_SOVITS_RUNTIME_DIR/api_${GPT_SOVITS_PORT}.pid"
LOG_FILE="$GPT_SOVITS_RUNTIME_DIR/api_${GPT_SOVITS_PORT}.log"

resolve_path() {
  local path="$1"
  if [[ "$path" == /* ]]; then
    echo "$path"
  else
    echo "$GPT_SOVITS_ROOT/$path"
  fi
}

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

require_file() {
  if [[ ! -f "$1" ]]; then
    echo "Required file not found: $1" >&2
    exit 1
  fi
}

require_dir() {
  if [[ ! -d "$1" ]]; then
    echo "Required directory not found: $1" >&2
    exit 1
  fi
}

GPT_MODEL_PATH="$(resolve_path "$GPT_SOVITS_GPT_PATH")"
SOVITS_MODEL_PATH="$(resolve_path "$GPT_SOVITS_SOVITS_PATH")"

require_dir "$GPT_SOVITS_ROOT"
require_file "$GPT_SOVITS_PYTHON"
require_file "$GPT_SOVITS_ROOT/api.py"
require_file "$GPT_MODEL_PATH"
require_file "$SOVITS_MODEL_PATH"
mkdir -p "$GPT_SOVITS_RUNTIME_DIR"

if [[ -f "$PID_FILE" ]]; then
  existing_pid="$(cat "$PID_FILE")"
  if is_running "$existing_pid" && is_gpt_sovits_api_process "$existing_pid"; then
    if is_port_ready; then
      echo "GPT-SoVITS API already ready: pid=$existing_pid host=$GPT_SOVITS_HOST port=$GPT_SOVITS_PORT"
      exit 0
    fi
    echo "GPT-SoVITS managed pid is alive but port is not ready; restarting: pid=$existing_pid" >&2
    terminate_pid "$existing_pid"
  fi
  rm -f "$PID_FILE"
fi

if is_port_ready; then
  mapfile -t pids < <(find_gpt_sovits_api_pids)
  if (( ${#pids[@]} > 0 )); then
    echo "${pids[0]}" > "$PID_FILE"
    echo "GPT-SoVITS API already ready: pid=${pids[0]} host=$GPT_SOVITS_HOST port=$GPT_SOVITS_PORT"
    exit 0
  fi
  echo "Port already in use but no matching GPT-SoVITS API process was found: $GPT_SOVITS_HOST:$GPT_SOVITS_PORT" >&2
  exit 1
fi

cd "$GPT_SOVITS_ROOT"
export PYTHONPATH="$GPT_SOVITS_ROOT${PYTHONPATH:+:$PYTHONPATH}"
if [[ -d "$GPT_SOVITS_NPP_LIB" ]]; then
  export LD_LIBRARY_PATH="$GPT_SOVITS_NPP_LIB${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
fi

nohup "$GPT_SOVITS_PYTHON" "$GPT_SOVITS_ROOT/api.py" \
  -s "$SOVITS_MODEL_PATH" \
  -g "$GPT_MODEL_PATH" \
  -a "$GPT_SOVITS_HOST" \
  -p "$GPT_SOVITS_PORT" \
  -sm "$GPT_SOVITS_STREAM_MODE" \
  -mt "$GPT_SOVITS_MEDIA_TYPE" \
  -st "$GPT_SOVITS_SUB_TYPE" \
  > "$LOG_FILE" 2>&1 < /dev/null &

pid="$!"
echo "$pid" > "$PID_FILE"

started="$(date +%s)"
while is_running "$pid"; do
  if is_port_ready; then
    echo "GPT-SoVITS API ready: pid=$pid host=$GPT_SOVITS_HOST port=$GPT_SOVITS_PORT log=$LOG_FILE"
    exit 0
  fi
  now="$(date +%s)"
  if (( now - started >= GPT_SOVITS_READY_TIMEOUT_S )); then
    echo "GPT-SoVITS API did not become ready in ${GPT_SOVITS_READY_TIMEOUT_S}s: pid=$pid log=$LOG_FILE" >&2
    terminate_pid "$pid"
    rm -f "$PID_FILE"
    exit 1
  fi
  sleep 2
done

echo "GPT-SoVITS API exited before becoming ready: pid=$pid log=$LOG_FILE" >&2
rm -f "$PID_FILE"
exit 1
