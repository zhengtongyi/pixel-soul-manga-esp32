#!/usr/bin/env python3
"""T13: Session adapter exposes WebSocket rx queue polling and maps events to Session rx items."""

from __future__ import annotations

import pathlib
import sys


CASE_ID = "T13_RX_QUEUE_POLL_REGISTERED"
ROOT = pathlib.Path(__file__).resolve().parents[5]
ADAPTER = ROOT / "components" / "service" / "src" / "session" / "session_adapters.c"
SOURCE = ROOT / "components" / "service" / "src" / "session" / "session.c"
HEADER = ROOT / "components" / "service" / "include" / "session.h"
INTERNAL = ROOT / "components" / "service" / "src" / "session" / "session_internal.h"


def require(condition: bool, reason: str) -> None:
    if not condition:
        raise AssertionError(reason)


def main() -> int:
    result = "FAIL"
    reason = ""
    try:
        adapter = ADAPTER.read_text(encoding="utf-8")
        source = SOURCE.read_text(encoding="utf-8")
        header = HEADER.read_text(encoding="utf-8")
        internal = INTERNAL.read_text(encoding="utf-8")
        require("session_adapter_poll_websocket_rx" not in header, "poll adapter leaked into public session.h")
        require("session_adapter_poll_websocket_rx" in internal, "missing poll API in private session_internal.h")
        require("session_adapter_poll_websocket_rx" in adapter, "missing poll implementation")
        require("xQueueReceive" in adapter, "adapter does not consume rx_queue")
        require("WEBSOCKET_RX_JSON" in adapter and "SESSION_WS_RX_JSON" in adapter, "JSON rx mapping missing")
        require("WEBSOCKET_RX_IDLE_TIMEOUT" in adapter and "SESSION_WS_RX_IDLE_TIMEOUT" in adapter, "idle timeout mapping missing")
        require("WEBSOCKET_RX_CLOSED" in adapter and "SESSION_WS_RX_CLOSED" in adapter, "closed mapping missing")
        require("WEBSOCKET_RX_ERROR" in adapter and "SESSION_WS_RX_ERROR" in adapter, "error mapping missing")
        require("session_handle_websocket_rx" in source, "session rx handler missing")
        result = "PASS"
        return 0
    except Exception as exc:
        reason = f"{type(exc).__name__}: {exc}"
        return 1
    finally:
        print(f"CASE: {CASE_ID}")
        print(f"RESULT: {result}")
        print(f"REASON: {reason}")


if __name__ == "__main__":
    sys.exit(main())
