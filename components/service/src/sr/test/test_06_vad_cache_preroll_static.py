#!/usr/bin/env python3
"""T06: SRService sends ESP-SR vad_cache when a new VAD speech segment starts."""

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
    match = re.search(rf"static .*?\b{name}\([^)]*\)\s*\{{", source)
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


def test_vad_cache_is_sent_once_when_upload_segment_starts() -> None:
    source = read_source()
    handle_pcm = extract_function(source, "sr_handle_streaming_pcm_locked")
    reset_stream = extract_function(source, "sr_stream_reset_locked")

    assert "bool vad_upload_active;" in source
    assert "s_sr.vad_upload_active = false;" in reset_stream
    assert "bool vad_start = vad_speech && !s_sr.vad_upload_active;" in handle_pcm
    assert "res->vad_cache != NULL" in handle_pcm
    assert "res->vad_cache_size > 0" in handle_pcm
    assert "sr_stream_write_locked(res->vad_cache, (size_t)res->vad_cache_size);" in handle_pcm
    assert "s_sr.vad_upload_active = vad_should_upload;" in handle_pcm

    start_index = handle_pcm.index("bool vad_start = vad_speech && !s_sr.vad_upload_active;")
    cache_index = handle_pcm.index("sr_stream_write_locked(res->vad_cache, (size_t)res->vad_cache_size);")
    data_index = handle_pcm.index("sr_stream_write_locked(res->data, (size_t)res->data_size);")
    active_index = handle_pcm.index("s_sr.vad_upload_active = vad_should_upload;")
    assert start_index < cache_index < data_index < active_index


def main() -> int:
    result = "FAIL"
    reason = ""
    try:
        test_vad_cache_is_sent_once_when_upload_segment_starts()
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
