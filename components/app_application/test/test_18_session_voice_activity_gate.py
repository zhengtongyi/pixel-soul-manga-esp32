#!/usr/bin/env python3
"""T18: Session state drives the SR voice activity gate."""

from __future__ import annotations

import pathlib
import re
import sys


CASE_ID = "T18_SESSION_VOICE_ACTIVITY_GATE"
ROOT = pathlib.Path(__file__).resolve().parents[3]
SOURCE = ROOT / "components" / "app_application" / "src" / "app_session_controller.c"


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
        source = SOURCE.read_text(encoding="utf-8")
        sync = function_body(source, "sync_voice_activity")
        update = function_body(source, "on_session_update")
        poll = function_body(source, "app_session_controller_poll")
        reset = function_body(source, "reset_session_runtime")

        for condition in (
            "snap->session_active",
            "snap->state == SESSION_STATE_LISTENING",
            "snap->wake_sent",
            "snap->voice_input_ready",
            "!snap->output_context_active",
        ):
            require(condition in sync, f"voice activity gate missing condition: {condition}")
        require("if (!enabled && snap->streaming_enabled)" in sync and
                "set_publish(false);" in sync,
                "closing voice activity must also close Session publish")
        require("sr_service_set_voice_activity_enabled(enabled)" in sync,
                "Session policy must drive SR voice activity gate")
        require("sync_voice_activity(&snap);" in update,
                "Session updates must synchronize the SR voice activity gate")
        require("sync_voice_activity(&after);" in poll,
                "playback drain polling must reopen LISTENING voice activity")
        require("sr_service_set_voice_activity_enabled(false)" in reset,
                "runtime reset must close SR voice activity")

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
