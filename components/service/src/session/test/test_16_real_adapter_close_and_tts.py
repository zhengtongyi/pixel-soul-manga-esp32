#!/usr/bin/env python3
"""T16: Session real adapters close WebSocket transport and own TTS downlink lifecycle."""

from __future__ import annotations

import pathlib
import sys


CASE_ID = "T16_REAL_ADAPTER_CLOSE_AND_TTS"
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
        require("session_adapter_" not in header, "adapter APIs leaked into public session.h")
        require("session_adapter_close_transport" in internal, "missing close transport API in private session_internal.h")
        require("session_adapter_close_transport" in adapter, "missing close transport adapter implementation")
        require("websocket_task_close" in adapter, "adapter does not close WebSocketTask")
        require("websocket_task_destroy" in adapter, "adapter does not destroy WebSocketTask")
        require("xQueueCreateWithCaps" in adapter, "adapter must allocate WebSocket JSON queues with memory caps")
        require("vQueueDeleteWithCaps" in adapter, "adapter must delete capped WebSocket JSON queues correctly")
        require("MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT" in adapter,
                "WebSocket JSON queues must live in PSRAM to preserve internal heap")
        require("session_adapter_clear_downlink" in internal, "missing clear downlink API in private session_internal.h")
        require("session_adapter_clear_downlink" in adapter, "missing clear downlink adapter implementation")
        require("tts_player_create" in adapter, "adapter does not create TTS player")
        require("tts_player_clear" in adapter, "adapter does not clear TTS downlink")
        require("session_adapter_stop_downlink" in internal, "missing stop downlink API in private session_internal.h")
        require("session_adapter_stop_downlink" in adapter, "missing stop downlink adapter implementation")
        require("tts_player_stop" in adapter, "adapter does not stop TTS player")
        require("tts_player_destroy" in adapter, "adapter does not destroy TTS player")
        require("session_adapter_close_transport" in source, "Session does not call close transport adapter")
        require("session_adapter_stop_downlink" in source, "Session does not call stop downlink adapter")
        require("session_adapter_clear_downlink" in source, "Session does not call clear downlink adapter")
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
