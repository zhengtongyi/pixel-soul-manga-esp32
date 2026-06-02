#!/usr/bin/env python3
"""T28: Wake greeting must finish before LISTENING voice activity can publish audio."""

from __future__ import annotations

import pathlib
import re
import sys


CASE_ID = "T28_VOICE_INPUT_READY_GATE_STATIC"
ROOT = pathlib.Path(__file__).resolve().parents[5]
SESSION_H = ROOT / "components" / "service" / "include" / "session.h"
SESSION_C = ROOT / "components" / "service" / "src" / "session" / "session.c"
APP_CTRL = ROOT / "components" / "app_application" / "src" / "app_session_controller.c"
WS1_RUNNER = ROOT / "components" / "test" / "src" / "test_ws1_smoke.c"


def require(condition: bool, reason: str) -> None:
    if not condition:
        raise AssertionError(reason)


def function_body(source: str, name: str) -> str:
    match = re.search(rf"\b{name}\([^)]*\)\s*\{{", source)
    require(match is not None, f"missing function {name}")
    depth = 0
    for index in range(match.end() - 1, len(source)):
        if source[index] == "{":
            depth += 1
        elif source[index] == "}":
            depth -= 1
            if depth == 0:
                return source[match.start():index + 1]
    raise AssertionError(f"unterminated function {name}")


def main() -> int:
    result = "FAIL"
    reason = ""
    try:
        header = SESSION_H.read_text(encoding="utf-8")
        session = SESSION_C.read_text(encoding="utf-8")
        app = APP_CTRL.read_text(encoding="utf-8")
        ws1 = WS1_RUNNER.read_text(encoding="utf-8")

        set_publish = function_body(session, "session_set_audio_publish_enabled")
        start_ack = function_body(session, "session_handle_start_ack")
        output_text = function_body(session, "session_handle_output_text")
        app_voice_start = function_body(app, "handle_voice_start")
        ws1_sr_event = function_body(ws1, "ws1_smoke_on_sr_event")

        require("bool voice_input_ready;" in header,
                "Session snapshot must expose the formal voice input window")
        require("s_session.voice_input_ready = false;" in start_ack,
                "wake_start must keep voice input closed before the greeting")
        require("s_session.voice_input_ready = true;" in output_text,
                "first output_text must open the formal voice input window")
        require("enabled && !s_session.voice_input_ready" in set_publish,
                "Session API must reject publish enable before the greeting output")
        require("snap.voice_input_ready" in app_voice_start,
                "default App controller must gate LISTENING publish on voice input readiness")
        require("snap.voice_input_ready" in ws1_sr_event,
                "WS1 smoke runner must gate LISTENING publish on voice input readiness")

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
