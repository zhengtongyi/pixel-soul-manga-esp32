#!/usr/bin/env bash
set -euo pipefail

GPT_SOVITS_ROOT="${GPT_SOVITS_ROOT:-/root/ai/GPT-SoVITS}"
GPT_SOVITS_PYTHON="${GPT_SOVITS_PYTHON:-/root/miniconda3/envs/gpt-sovits/bin/python}"
GPT_SOVITS_HOST="${GPT_SOVITS_HOST:-127.0.0.1}"
GPT_SOVITS_PORT="${GPT_SOVITS_PORT:-9880}"
GPT_SOVITS_GPT_PATH="${GPT_SOVITS_GPT_PATH:-GPT_SoVITS/pretrained_models/s1v3.ckpt}"
GPT_SOVITS_SOVITS_PATH="${GPT_SOVITS_SOVITS_PATH:-GPT_SoVITS/pretrained_models/v2Pro/s2Gv2ProPlus.pth}"
GPT_SOVITS_STREAM_MODE="${GPT_SOVITS_STREAM_MODE:-close}"
GPT_SOVITS_MEDIA_TYPE="${GPT_SOVITS_MEDIA_TYPE:-wav}"
GPT_SOVITS_SUB_TYPE="${GPT_SOVITS_SUB_TYPE:-int16}"
GPT_SOVITS_RUNTIME_DIR="${GPT_SOVITS_RUNTIME_DIR:-/tmp/pixel_soul_gpt_sovits}"
GPT_SOVITS_READY_TIMEOUT_S="${GPT_SOVITS_READY_TIMEOUT_S:-240}"
GPT_SOVITS_NPP_LIB="${GPT_SOVITS_NPP_LIB:-/root/miniconda3/envs/gpt-sovits/lib/python3.10/site-packages/nvidia/npp/lib}"

PID_FILE="$GPT_SOVITS_RUNTIME_DIR/api_${GPT_SOVITS_PORT}.pid"
LOG_FILE="$GPT_SOVITS_RUNTIME_DIR/api_${GPT_SOVITS_PORT}.log"

is_running() {
  local pid="$1"
  [[ -n "$pid" ]] && kill -0 "$pid" 2>/dev/null
}

is_gpt_sovits_api_process() {
  local pid="$1"
  local cmdline
  cmdline="$(tr '\0' ' ' < "/proc/$pid/cmdline" 2>/dev/null || true)"
  [[ "$cmdline" == *"api.py"* && "$cmdline" == *"$GPT_SOVITS_PORT"* ]]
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

mkdir -p "$GPT_SOVITS_RUNTIME_DIR"

if [[ -f "$PID_FILE" ]]; then
  existing_pid="$(cat "$PID_FILE")"
  if is_running "$existing_pid" && is_gpt_sovits_api_process "$existing_pid"; then
    echo "GPT-SoVITS API already running: pid=$existing_pid host=$GPT_SOVITS_HOST port=$GPT_SOVITS_PORT"
    exit 0
  fi
  rm -f "$PID_FILE"
fi

if is_port_ready; then
  echo "Port already in use: host=$GPT_SOVITS_HOST port=$GPT_SOVITS_PORT. No managed pid file found; not starting another GPT-SoVITS API." >&2
  exit 1
fi

cd "$GPT_SOVITS_ROOT"
export PYTHONPATH="$GPT_SOVITS_ROOT${PYTHONPATH:+:$PYTHONPATH}"
if [[ -d "$GPT_SOVITS_NPP_LIB" ]]; then
  export LD_LIBRARY_PATH="$GPT_SOVITS_NPP_LIB${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
fi

nohup "$GPT_SOVITS_PYTHON" api.py \
  -s "$GPT_SOVITS_SOVITS_PATH" \
  -g "$GPT_SOVITS_GPT_PATH" \
  -a "$GPT_SOVITS_HOST" \
  -p "$GPT_SOVITS_PORT" \
  -sm "$GPT_SOVITS_STREAM_MODE" \
  -mt "$GPT_SOVITS_MEDIA_TYPE" \
  -st "$GPT_SOVITS_SUB_TYPE" \
  > "$LOG_FILE" 2>&1 < /dev/null &

pid="$!"
echo "$pid" > "$PID_FILE"

start_time="$(date +%s)"
while is_running "$pid"; do
  if is_port_ready; then
    echo "GPT-SoVITS API ready: pid=$pid host=$GPT_SOVITS_HOST port=$GPT_SOVITS_PORT log=$LOG_FILE"
    exit 0
  fi
  now="$(date +%s)"
  if (( now - start_time >= GPT_SOVITS_READY_TIMEOUT_S )); then
    echo "GPT-SoVITS API did not become ready in ${GPT_SOVITS_READY_TIMEOUT_S}s: pid=$pid log=$LOG_FILE" >&2
    exit 1
  fi
  sleep 2
done

echo "GPT-SoVITS API exited before becoming ready: pid=$pid log=$LOG_FILE" >&2
exit 1
