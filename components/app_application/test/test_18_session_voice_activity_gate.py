#!/usr/bin/env python3
"""T18: Session owns the SR voice activity gate."""

from __future__ import annotations

import pathlib
import re
import sys


CASE_ID = "T18_SESSION_VOICE_ACTIVITY_GATE"
ROOT = pathlib.Path(__file__).resolve().parents[3]
APP_SOURCE = ROOT / "components" / "app_application" / "src" / "app_ai_runtime.c"
SESSION_H = ROOT / "components" / "service" / "include" / "session.h"
SESSION_C = ROOT / "components" / "service" / "src" / "session" / "session.c"
SESSION_ADAPTER = ROOT / "components" / "service" / "src" / "session" / "session_adapters.c"


def require(condition: bool, reason: str) -> None:
    if not condition:
        raise AssertionError(reason)


def function_body(source: str, name: str) -> str:
    match = re.search(
        rf"(?:static\s+)?(?:void|bool|esp_err_t)\s+{name}\s*\([^)]*\)\s*\{{",
        source,
    )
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
    return source[start : pos - 1]


def main() -> int:
    result = "FAIL"
    reason = ""
    try:
        app = APP_SOURCE.read_text(encoding="utf-8")
        header = SESSION_H.read_text(encoding="utf-8")
        session = SESSION_C.read_text(encoding="utf-8")
        adapter = SESSION_ADAPTER.read_text(encoding="utf-8")
        set_voice = function_body(session, "session_set_voice_input")
        voice_start = function_body(session, "session_handle_voice_activity_start")
        start_ack = function_body(session, "session_handle_start_ack")
        turn_new = function_body(session, "session_handle_turn_new")
        output_text = function_body(session, "session_handle_output_text")
        sync_output = function_body(session, "session_sync_output")

        require("bool voice_input_open;" in header,
                "Session snapshot must expose the voice input gate")
        require("session_adapter_set_voice_activity_enabled(open)" in set_voice,
                "Session must drive the SR voice activity adapter")
        require("session_set_audio_publish(false)" in set_voice,
                "closing voice input must close audio publish")
        require("!s_session.voice_input_open" in voice_start and
                "SESSION_STATE_LISTENING" not in voice_start and
                "voice_input_ready" not in voice_start and
                "output_context_active" not in voice_start,
                "voice activity event handler must use the single Session-owned voice input gate")
        require(voice_start.find("session_set_audio_publish(true)") <
                voice_start.find("session_publish_voice_prefix()"),
                "voice activity start must clear/open uplink before publishing vad_cache/pre-roll")
        require("session_set_voice_input(false);" in start_ack,
                "start_ack must keep voice input closed")
        require("session_set_voice_input(false);" in turn_new,
                "new turn must close voice input")
        require("session_set_voice_input(false);" in output_text,
                "output_text must close voice input")
        require("session_set_voice_input(true);" in sync_output,
                "playback drain polling must open voice input")
        require("sr_service_set_voice_activity_enabled(enabled)" in adapter,
                "real Session adapter must connect voice activity to SR")
        require("sync_voice_activity" not in app and
                "sr_service_set_voice_activity_enabled" not in app,
                "AppAIRuntime must not duplicate Session voice activity policy")
        require("voice_input_open" in function_body(app, "app_ai_runtime_get_ai_model"),
                "AppAIRuntime may use voice_input_open only for UI projection")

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
