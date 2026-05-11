#!/usr/bin/env bash
set -euo pipefail

GPT_SOVITS_PORT="${GPT_SOVITS_PORT:-9880}"
GPT_SOVITS_RUNTIME_DIR="${GPT_SOVITS_RUNTIME_DIR:-/tmp/pixel_soul_gpt_sovits}"
GPT_SOVITS_STOP_TIMEOUT_S="${GPT_SOVITS_STOP_TIMEOUT_S:-30}"

PID_FILE="$GPT_SOVITS_RUNTIME_DIR/api_${GPT_SOVITS_PORT}.pid"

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

if [[ ! -f "$PID_FILE" ]]; then
  echo "GPT-SoVITS API pid file not found: $PID_FILE"
  exit 0
fi

pid="$(cat "$PID_FILE")"
if ! is_running "$pid"; then
  rm -f "$PID_FILE"
  echo "GPT-SoVITS API already stopped: pid=$pid"
  exit 0
fi

if ! is_gpt_sovits_api_process "$pid"; then
  echo "Refusing to stop pid=$pid because it does not look like GPT-SoVITS API on port $GPT_SOVITS_PORT" >&2
  exit 1
fi

kill "$pid"
start_time="$(date +%s)"
while is_running "$pid"; do
  now="$(date +%s)"
  if (( now - start_time >= GPT_SOVITS_STOP_TIMEOUT_S )); then
    kill -9 "$pid" 2>/dev/null || true
    break
  fi
  sleep 1
done

rm -f "$PID_FILE"
echo "GPT-SoVITS API stopped: pid=$pid port=$GPT_SOVITS_PORT"
