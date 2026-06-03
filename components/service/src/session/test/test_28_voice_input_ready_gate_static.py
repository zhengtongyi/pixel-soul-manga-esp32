#!/usr/bin/env python3
"""T28: Wake greeting must finish before Session opens voice input."""

from __future__ import annotations

import pathlib
import re
import sys


CASE_ID = "T28_VOICE_INPUT_OPEN_GATE_STATIC"
ROOT = pathlib.Path(__file__).resolve().parents[5]
SESSION_H = ROOT / "components" / "service" / "include" / "session.h"
SESSION_C = ROOT / "components" / "service" / "src" / "session" / "session.c"
APP_CTRL = ROOT / "components" / "app_application" / "src" / "app_ai_runtime.c"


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

        set_publish = function_body(session, "session_set_audio_publish")
        start_ack = function_body(session, "session_handle_start_ack")
        output_text = function_body(session, "session_handle_output_text")
        sync_output = function_body(session, "session_sync_output")
        voice_start = function_body(session, "session_handle_voice_activity_start")
        set_voice_input = function_body(session, "session_set_voice_input")

        require("bool voice_input_open;" in header,
                "Session snapshot must expose the formal voice input gate")
        require("session_set_voice_input(false);" in start_ack,
                "wake_start must keep voice input closed before the greeting")
        require("session_set_voice_input(false);" in output_text,
                "output_text/SPEAKING must keep voice input closed")
        require("session_set_voice_input(true);" in sync_output,
                "local playback drain must open the next formal input window")
        require("voice_input_open" not in set_publish,
                "audio publish setter must stay a pure execution switch")
        require("session_clear_uplink()" in set_publish,
                "audio publish open/close must clear queued uplink PCM at the Session boundary")
        require("voice_input_open" in voice_start and
                "SESSION_STATE_LISTENING" not in voice_start and
                "output_context_active" not in voice_start,
                "voice start handler must use only the Session-owned voice input gate")
        require(voice_start.find("session_set_audio_publish(true)") <
                voice_start.find("session_publish_voice_prefix()"),
                "voice start must clear/open audio publish before writing vad_cache/pre-roll prefix")
        require("session_adapter_set_voice_activity_enabled(open)" in set_voice_input,
                "Session voice input gate must drive the SR voice activity adapter")
        require("voice_input_ready" not in app,
                "AppAIRuntime must not use the retired voice_input_ready field")
        require("voice_input_open" in function_body(app, "app_ai_runtime_get_ai_model"),
                "AppAIRuntime may use voice_input_open only for WAIT SESSION projection")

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
