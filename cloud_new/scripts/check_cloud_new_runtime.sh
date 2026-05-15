#!/usr/bin/env bash
set -euo pipefail

AUTO_START="${PIXEL_SOUL_APP_AUTO_START_DEPS:-0}"

port_ready() {
  python3 - "$1" "$2" <<'PY'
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

check_service() {
  local name="$1"
  local host="$2"
  local port="$3"
  local script="$4"

  if port_ready "$host" "$port"; then
    echo "$name ready: $host:$port"
    return
  fi

  if [[ "$AUTO_START" == "1" ]]; then
    bash "$script"
    if port_ready "$host" "$port"; then
      echo "$name ready: $host:$port"
      return
    fi
  fi

  echo "$name not ready: $host:$port" >&2
  exit 1
}

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"

check_service "Hermes gateway" "127.0.0.1" "${HERMES_GATEWAY_PORT:-8645}" "$ROOT_DIR/cloud_new/scripts/start_hermes_gateway.sh"
check_service "GPT-SoVITS API" "127.0.0.1" "${GPT_SOVITS_PORT:-9880}" "$ROOT_DIR/cloud_new/scripts/start_gpt_sovits_api.sh"
