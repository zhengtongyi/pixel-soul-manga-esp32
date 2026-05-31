#!/usr/bin/env python3
"""T17: Non-host Session starts a worker that polls WebSocket rx items and handles them."""

from __future__ import annotations

import pathlib
import sys


CASE_ID = "T17_SESSION_WORKER_POLLS_RX"
ROOT = pathlib.Path(__file__).resolve().parents[5]
SOURCE = ROOT / "components" / "service" / "src" / "session" / "session.c"


def require(condition: bool, reason: str) -> None:
    if not condition:
        raise AssertionError(reason)


def main() -> int:
    result = "FAIL"
    reason = ""
    try:
        source = SOURCE.read_text(encoding="utf-8")
        require("xTaskCreate" in source, "Session does not create a worker task")
        require("session_worker_task" in source, "missing Session worker task")
        require("session_adapter_poll_websocket_rx" in source, "Session worker does not poll WebSocket rx")
        require("session_handle_websocket_rx" in source, "Session worker does not handle polled rx items")
        require("vTaskDelete" in source, "Session worker does not terminate cleanly")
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
