#!/usr/bin/env python3
"""T30: KEY interrupt docs describe turn_terminate wire protocol."""

from __future__ import annotations

import pathlib
import re
import sys


CASE_ID = "T30_LOCAL_INTERRUPT_DOCS_STATIC"
ROOT = pathlib.Path(__file__).resolve().parents[5]
PROTOCOL_DOC = ROOT / "components" / "service" / "src" / "protocol" / "PROTOCOL_MODULE.md"
SESSION_DOC = ROOT / "components" / "service" / "src" / "session" / "SESSION_MODULE.md"
APP_DOC = ROOT / "components" / "app_application" / "APP_APPLICATION_MODULE.md"
SR_DOC = ROOT / "components" / "service" / "src" / "sr" / "SR_SERVICE_MODULE.md"
SESSION_H = ROOT / "components" / "service" / "include" / "session.h"
SESSION_C = ROOT / "components" / "service" / "src" / "session" / "session.c"
SESSION_INTERNAL = ROOT / "components" / "service" / "src" / "session" / "session_internal.h"
SESSION_ADAPTER = ROOT / "components" / "service" / "src" / "session" / "session_adapters.c"
SR_H = ROOT / "components" / "service" / "include" / "sr_service.h"
SR_C = ROOT / "components" / "service" / "src" / "sr" / "sr_service.c"
WEBSOCKET_H = ROOT / "components" / "service" / "include" / "websocket_task.h"
WEBSOCKET_C = ROOT / "components" / "service" / "src" / "websocket" / "websocket_task.c"


def require(condition: bool, reason: str) -> None:
    if not condition:
        raise AssertionError(reason)


def function_body(source: str, name: str) -> str:
    match = re.search(rf"\b(?:static\s+)?esp_err_t\s+{re.escape(name)}\s*\([^)]*\)\s*\{{", source)
    require(match is not None, f"missing function {name}")
    start = match.end()
    depth = 1
    pos = start
    while pos < len(source) and depth:
        if source[pos] == "{":
            depth += 1
        elif source[pos] == "}":
            depth -= 1
        pos += 1
    require(depth == 0, f"unterminated function {name}")
    return source[start:pos - 1]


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
        sr_h = SR_H.read_text(encoding="utf-8")
        sr_c = SR_C.read_text(encoding="utf-8")
        websocket_h = WEBSOCKET_H.read_text(encoding="utf-8")
        websocket_c = WEBSOCKET_C.read_text(encoding="utf-8")
        all_docs = "\n".join((protocol_doc, session_doc, app_doc, sr_doc))

        require("turn_terminate" in protocol_doc and "turn_terminate_ack" in protocol_doc,
                "protocol doc must document turn_terminate naming")
        require('"type": "turn_terminate"' in protocol_doc,
                "protocol doc must include the turn_terminate request shape")
        require('"type": "turn_terminate_ack"' in protocol_doc,
                "protocol doc must include the turn_terminate ack shape")
        require("protocol_build_turn_terminate" in protocol_doc,
                "protocol doc must document the turn_terminate builder")
        require("output_interrupt" not in all_docs,
                "docs must not keep the old output_interrupt name")

        require("session_terminate_turn" in session_h,
                "Session public API must expose protocol turn terminate")
        require("session_terminate_turn(reason)" in session_doc,
                "Session doc must describe the turn terminate API")
        require("发送 `turn_terminate`" in session_doc and "不等待 ACK" in session_doc,
                "Session doc must say turn terminate sends wire message but local UX does not wait for ACK")
        require("KEY single click while AI SPEAKING" in app_doc and "turn_terminate" in app_doc,
                "App doc must document KEY SPEAKING protocol interrupt")
        require("KEY turn terminate" in sr_doc and "audio_publish_enabled=false" in sr_doc,
                "SR doc must document that KEY interrupt leaves audio publish closed")
        require("SPEAKING 默认关闭 Voice Activity" in sr_doc,
                "SR doc must document that SPEAKING does not use automatic Voice Activity barge-in")

        terminate_api = function_body(session_c, "session_terminate_turn")
        local_api = function_body(session_c, "session_interrupt_output_local")
        set_publish_api = function_body(session_c, "session_set_audio_publish")
        turn_done_api = function_body(session_c, "session_handle_turn_done")
        clear_tx_api = function_body(sr_c, "sr_service_clear_audio_tx")
        require("protocol_build_turn_terminate" in terminate_api and "session_send_json" in terminate_api,
                "turn terminate implementation must build and send wire JSON")
        require("session_interrupt_output_local" in terminate_api,
                "turn terminate must reuse local immediate output stop")
        require('snprintf(s_session.active_turn_id, sizeof(s_session.active_turn_id), "-1");' in local_api,
                "local interrupt must invalidate active_turn_id until the next turn_new")
        require("session_set_downlink_enabled(false)" in local_api,
                "turn terminate must close the downlink gate so late binary PCM is dropped")
        require("session_set_audio_publish(false)" in local_api,
                "turn terminate must close the uplink through the Session publish boundary")
        require("session_clear_uplink()" in set_publish_api,
                "audio publish open/close must clear queued uplink PCM")
        interrupted_done = turn_done_api[:turn_done_api.find("if (!session_match_turn")]
        require("session_set_downlink_enabled(true)" not in interrupted_done,
                "interrupted old turn_done must not reopen downlink before next turn_new")
        require("session_adapter_clear_uplink" in session_internal and
                "sr_service_clear_audio_tx()" in session_adapter,
                "Session adapter must bridge uplink clear to SRService")
        require("sr_service_clear_audio_tx" in sr_h and "sr_audio_tx_reset_locked();" in clear_tx_api,
                "SRService must expose a simple clear audio tx execution API")
        require("pre_roll_len" not in clear_tx_api and "pending_vad_cache_len" not in clear_tx_api,
                "clearing queued uplink PCM must not discard vad_cache/pre-roll")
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
