#!/usr/bin/env python3
"""T09: SR detect pipeline is wake detect, voice detect, then authorized publish."""

from __future__ import annotations

import pathlib
import re
import sys


CASE_ID = "T09_SR_DETECT_PIPELINE_STATIC"
REPO_ROOT = pathlib.Path(__file__).resolve().parents[5]
SR_HEADER = REPO_ROOT / "components" / "service" / "include" / "sr_service.h"
SR_SOURCE = REPO_ROOT / "components" / "service" / "src" / "sr" / "sr_service.c"


def extract_function(source: str, name: str) -> str:
    match = re.search(rf"static .*?\b{name}\([^)]*\)\s*\{{", source)
    assert match is not None, f"missing function {name}"
    start = match.start()
    depth = 0
    for index in range(match.end() - 1, len(source)):
        if source[index] == "{":
            depth += 1
        elif source[index] == "}":
            depth -= 1
            if depth == 0:
                return source[start : index + 1]
    raise AssertionError(f"unterminated function {name}")


def main() -> int:
    result = "FAIL"
    reason = ""
    try:
        header = SR_HEADER.read_text(encoding="utf-8")
        source = SR_SOURCE.read_text(encoding="utf-8")
        detect = extract_function(source, "sr_detect_task")
        process = extract_function(source, "sr_detect_locked")

        assert "SR_SERVICE_STATE_RUNNING" in header
        assert "SR_SERVICE_STATE_WAKE_DETECTED" not in header
        assert "sr_service_set_audio_publish_enabled" in header
        assert "sr_service_reset_wake" in header
        assert "bool wake_latched;" in source
        assert "bool audio_publish_enabled;" in source
        voice_detect = extract_function(source, "sr_detect_voice_locked")
        audio_publish = extract_function(source, "sr_publish_audio_locked")

        assert "sr_detect_locked(res)" in detect
        assert "sr_handle_wakeup_locked(res)" in process
        assert "if (!s_sr.wake_latched)" in process
        assert "sr_detect_voice_locked(res)" in process
        assert "sr_publish_audio_locked(res, &voice)" in process
        assert process.index("sr_handle_wakeup_locked(res)") < process.index("sr_detect_voice_locked(res)")
        assert process.index("sr_detect_voice_locked(res)") < process.index("sr_publish_audio_locked(res, &voice)")
        assert "sr_stream_write_locked" not in voice_detect
        assert "sr_publish_prefix_locked" not in voice_detect
        assert "sr_stream_write_locked(res->data, (size_t)res->data_size);" in audio_publish
        assert "sr_publish_prefix_locked();" not in audio_publish
        assert "sr_pre_roll_append_locked(res->data, (size_t)res->data_size);" in audio_publish
        assert "emit_event(events.wake ? SR_SERVICE_EVENT_WAKE_WORD" not in detect
        assert "sr_emit_detect_events(&events);" in detect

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
