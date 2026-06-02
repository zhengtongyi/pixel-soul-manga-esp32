#!/usr/bin/env python3
"""T30: Local KEY interrupt docs distinguish device control from turn_terminate wire protocol."""

from __future__ import annotations

import pathlib
import sys


CASE_ID = "T30_LOCAL_INTERRUPT_DOCS_STATIC"
ROOT = pathlib.Path(__file__).resolve().parents[5]
PROTOCOL_DOC = ROOT / "components" / "service" / "src" / "protocol" / "PROTOCOL_MODULE.md"
SESSION_DOC = ROOT / "components" / "service" / "src" / "session" / "SESSION_MODULE_DRAFT.md"
APP_DOC = ROOT / "components" / "app_application" / "APP_APPLICATION_MODULE.md"
SR_DOC = ROOT / "components" / "service" / "src" / "sr" / "SR_SERVICE_MODULE.md"
SESSION_H = ROOT / "components" / "service" / "include" / "session.h"
SESSION_C = ROOT / "components" / "service" / "src" / "session" / "session.c"
SESSION_INTERNAL = ROOT / "components" / "service" / "src" / "session" / "session_internal.h"
SESSION_ADAPTER = ROOT / "components" / "service" / "src" / "session" / "session_adapters.c"
WEBSOCKET_H = ROOT / "components" / "service" / "include" / "websocket_task.h"
WEBSOCKET_C = ROOT / "components" / "service" / "src" / "websocket" / "websocket_task.c"


def require(condition: bool, reason: str) -> None:
    if not condition:
        raise AssertionError(reason)


def main() -> int:
    result = "FAIL"
    reason = ""
    try:
        protocol_doc = PROTOCOL_DOC.read_text(encoding="utf-8")
        session_doc = SESSION_DOC.read_text(encoding="utf-8")
        app_doc = APP_DOC.read_text(encoding="utf-8")
        sr_doc = SR_DOC.read_text(encoding="utf-8")
        session_h = SESSION_H.read_text(encoding="utf-8")
        session_c = SESSION_C.read_text(encoding="utf-8")
        session_internal = SESSION_INTERNAL.read_text(encoding="utf-8")
        session_adapter = SESSION_ADAPTER.read_text(encoding="utf-8")
        websocket_h = WEBSOCKET_H.read_text(encoding="utf-8")
        websocket_c = WEBSOCKET_C.read_text(encoding="utf-8")
        all_docs = "\n".join((protocol_doc, session_doc, app_doc, sr_doc))

        require("turn_terminate" in protocol_doc and "turn_terminate_ack" in protocol_doc,
                "protocol doc must reserve the agreed turn_terminate naming")
        require('"type": "turn_terminate"' in protocol_doc,
                "protocol doc must include the turn_terminate request shape")
        require('"type": "turn_terminate_ack"' in protocol_doc,
                "protocol doc must include the turn_terminate ack shape")
        require("local output interrupt" in protocol_doc and "不发送 `turn_terminate`" in protocol_doc,
                "protocol doc must say current KEY interrupt is local-only")
        require("output_interrupt" not in all_docs,
                "docs must not keep the old output_interrupt name")

        require("session_interrupt_output_local" in session_h,
                "Session public API must expose local output interrupt")
        require("session_interrupt_output_local(reason)" in session_doc,
                "Session doc must describe the local interrupt API")
        require("不发送 `turn_terminate`" in session_doc,
                "Session doc must say local interrupt does not send turn_terminate")
        require("KEY single click while AI SPEAKING" in app_doc,
                "App doc must document KEY SPEAKING local interrupt")
        require("KEY local output interrupt" in sr_doc and "audio_publish_enabled=false" in sr_doc,
                "SR doc must document that KEY interrupt leaves audio publish closed")
        require("SPEAKING 默认关闭 Voice Activity" in sr_doc,
                "SR doc must document that SPEAKING does not use automatic Voice Activity barge-in")

        interrupt_api = session_c[session_c.find("esp_err_t session_interrupt_output_local"):]
        interrupt_api = interrupt_api[: interrupt_api.find("\n}", interrupt_api.find("{")) + 2]
        require("session_send_json" not in interrupt_api,
                "local interrupt implementation must not send wire JSON")
        require("turn_terminate" not in interrupt_api,
                "local interrupt implementation must not build turn_terminate")
        require("session_set_downlink_enabled(false)" in interrupt_api,
                "local interrupt must close the downlink gate so late binary PCM is dropped")
        require("session_adapter_set_downlink_enabled" in session_internal and
                "websocket_task_set_rx_audio_enabled(s_session_ws_task, enabled)" in session_adapter,
                "Session adapter must bridge the downlink gate to WebSocketTask")
        require("websocket_task_set_rx_audio_enabled" in websocket_h and
                "rx_audio_enabled" in websocket_c and
                "WS_RX_AUDIO dropped" in websocket_c,
                "WebSocketTask must drop rx audio while the downlink gate is closed")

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
