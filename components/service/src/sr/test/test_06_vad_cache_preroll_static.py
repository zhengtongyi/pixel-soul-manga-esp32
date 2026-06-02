#!/usr/bin/env python3
"""T06: SRService exposes explicit vad_cache/pre-roll publishing."""

from __future__ import annotations

import pathlib
import re
import sys


CASE_ID = "T06_SR_VAD_CACHE_PREROLL_STATIC"
REPO_ROOT = pathlib.Path(__file__).resolve().parents[5]
SR_SERVICE_C = REPO_ROOT / "components" / "service" / "src" / "sr" / "sr_service.c"


def read_source() -> str:
    return SR_SERVICE_C.read_text(encoding="utf-8")


def extract_function(source: str, name: str) -> str:
    match = re.search(rf"(?:static\s+)?[\w\s\*_]+?\b{name}\([^)]*\)\s*\{{", source)
    assert match is not None, f"missing function {name}"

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


def test_vad_cache_and_preroll_are_internal_to_sr() -> None:
    source = read_source()
    voice_detect = extract_function(source, "sr_detect_voice_locked")
    audio_publish = extract_function(source, "sr_publish_audio_locked")
    publish_prefix = extract_function(source, "sr_service_publish_voice_prefix")
    reset_stream = extract_function(source, "sr_stream_reset_locked")

    assert "#define SR_SERVICE_PRE_ROLL_MS 200U" in source
    assert "#define SR_SERVICE_PRE_ROLL_BYTES" in source
    assert "pre_roll_buf" in source
    assert "pending_vad_cache" in source
    assert "sr_pre_roll_append_locked" in audio_publish
    assert "sr_publish_prefix_locked" not in audio_publish
    assert "sr_publish_prefix_locked();" in publish_prefix
    assert "s_sr.wake_latched" not in publish_prefix
    assert "s_sr.audio_publish_enabled" not in publish_prefix
    assert "res->vad_cache != NULL" in voice_detect
    assert "res->vad_cache_size > 0" in voice_detect
    assert "sr_pending_vad_cache_store_locked" in voice_detect
    assert "sr_stream_write_locked" not in voice_detect
    assert "s_sr.pre_roll_len = 0;" in reset_stream
    assert "s_sr.pending_vad_cache_len = 0;" in reset_stream


def main() -> int:
    result = "FAIL"
    reason = ""
    try:
        test_vad_cache_and_preroll_are_internal_to_sr()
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
