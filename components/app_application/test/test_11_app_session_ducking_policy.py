#!/usr/bin/env python3
"""T11: AppSessionController keeps Voice Activity scoped to LISTENING."""

from __future__ import annotations

import pathlib
import re
import sys


CASE_ID = "T11_APP_SESSION_VOICE_ACTIVITY_POLICY"
ROOT = pathlib.Path(__file__).resolve().parents[3]
CTRL_C = ROOT / "components" / "app_application" / "src" / "app_session_controller.c"


def require(condition: bool, reason: str) -> None:
    if not condition:
        raise AssertionError(reason)


def function_body(source: str, name: str) -> str:
    match = re.search(
        rf"static .*?\b{name}\([^)]*\)\s*\{{|esp_err_t\s+{name}\([^)]*\)\s*\{{|bool\s+{name}\([^)]*\)\s*\{{",
        source,
    )
    require(match is not None, f"missing function {name}")

    start = match.start()
    depth = 0
    for index in range(match.end() - 1, len(source)):
        char = source[index]
        if char == "{":
            depth += 1
        elif char == "}":
            depth -= 1
            if depth == 0:
                return source[start : index + 1]
    raise AssertionError(f"unterminated function {name}")


def main() -> int:
    result = "FAIL"
    reason = ""
    try:
        source = CTRL_C.read_text(encoding="utf-8")
        on_sr_event = function_body(source, "on_sr_event")
        on_session_update = function_body(source, "on_session_update")
        stop = function_body(source, "app_session_controller_stop")
        set_duck = function_body(source, "set_output_ducking")
        handle_voice_start = function_body(source, "handle_voice_start")
        handle_voice_end = function_body(source, "handle_voice_end")
        sync_voice_activity = function_body(source, "sync_voice_activity")
        poll = function_body(source, "app_session_controller_poll")

        require("bool output_ducking;" in source,
                "controller must remember current ducking state")
        require("handle_voice_start()" in on_sr_event,
                "voice activity start must be routed through the input policy helper")
        require("session_set_output_ducking(enabled)" in set_duck,
                "controller helper must call Session duck API")
        require("s_session_ctrl.output_ducking == enabled" in set_duck,
                "controller must avoid duplicate duck calls")

        require("SR_SERVICE_EVENT_VOICE_ACTIVITY_START" in on_sr_event,
                "SR voice activity start event is not handled")
        require("SR_SERVICE_EVENT_VOICE_ACTIVITY_END" in on_sr_event,
                "SR voice activity end event is not handled")
        require("session_set_audio_publish_enabled(true)" in source,
                "valid voice activity must enable audio publish")
        require("snap.state == SESSION_STATE_LISTENING" in handle_voice_start and
                "session_publish_voice_prefix()" in handle_voice_start and
                handle_voice_start.find("session_publish_voice_prefix()") < handle_voice_start.find("set_publish(true)"),
                "LISTENING voice start must publish vad_cache/pre-roll before opening audio publish")
        require("SESSION_STATE_SPEAKING" not in handle_voice_start,
                "Voice Activity start must not handle SPEAKING barge-in")
        require("session_set_audio_publish_enabled(false)" in source,
                "voice activity end must disable audio publish")
        require("snap.streaming_enabled" in handle_voice_end and
                "set_publish(false)" in handle_voice_end and
                "set_publish(true)" not in handle_voice_end,
                "voice end must close audio publish")
        require("snap->state == SESSION_STATE_LISTENING" in sync_voice_activity,
                "Voice Activity active gate must only open in LISTENING")
        require("snap->voice_input_ready" in sync_voice_activity,
                "Voice Activity active gate must wait until formal input is ready")
        require("!snap->output_context_active" in sync_voice_activity,
                "Voice Activity active gate must stay off while output context is active")
        require("set_publish(false)" in sync_voice_activity,
                "disabling Voice Activity must also close audio publish")
        require("sr_service_set_voice_activity_enabled(enabled)" in sync_voice_activity,
                "controller must drive SR Voice Activity active gate")
        require("barge_publish_pending" not in source and "can_barge_in" not in source,
                "playback auto barge-in state must be removed")
        require("sr_service_set_voice_profile" not in source and "SR_SERVICE_VOICE_PROFILE" not in source,
                "AppSessionController must not switch SR playback profiles")
        require("set_output_ducking(true)" not in source,
                "automatic playback ducking must not be reintroduced")
        require("set_output_ducking(false)" in source,
                "cleanup paths must still restore ducking")

        require("snap.state != SESSION_STATE_SPEAKING" in on_session_update,
                "Session update must restore ducking when leaving SPEAKING")
        require("!snap.output_context_active" in on_session_update,
                "Session update must restore ducking when output context closes")
        require("set_output_ducking(false)" in on_session_update,
                "Session update must disable ducking")
        require(stop.find("set_output_ducking(false)") < stop.find("session_stop_with_reason(\"user_exit\")"),
                "user exit must restore volume before stopping Session")
        require("session_publish_voice_prefix()" not in poll and "set_publish(true)" not in poll,
                "poll must not contain delayed playback publish logic")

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
