#!/usr/bin/env python3
"""T05: SRService bridges short VAD silence with RMS EMA instead of a fixed hangover."""

from __future__ import annotations

import pathlib
import re
import sys


CASE_ID = "T05_SR_VAD_RMS_EMA_BRIDGE_STATIC"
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


def test_vad_silence_bridge_uses_rms_ema_with_time_bounds() -> None:
    source = read_source()
    handle_pcm = extract_function(source, "sr_handle_streaming_pcm_locked")
    reset_stream = extract_function(source, "sr_stream_reset_locked")

    assert "#define SR_SERVICE_VAD_MIN_BRIDGE_MS 200U" in source
    assert "#define SR_SERVICE_VAD_MAX_BRIDGE_MS 800U" in source
    assert "#define SR_SERVICE_VAD_RMS_STOP_THRESHOLD 4U" in source
    assert "#define SR_SERVICE_VAD_RMS_ATTACK_NUM 35U" in source
    assert "#define SR_SERVICE_VAD_RMS_RELEASE_NUM 8U" in source
    assert "#define SR_SERVICE_VAD_RMS_ALPHA_DEN 100U" in source
    assert "SR_SERVICE_VAD_UPLOAD_HANGOVER_MS" not in source
    assert "int64_t last_vad_speech_ms;" in source
    assert "uint32_t vad_rms_ema;" in source
    assert "s_sr.last_vad_speech_ms = 0;" in reset_stream
    assert "s_sr.vad_rms_ema = 0;" in reset_stream
    assert "now_ms = sr_now_ms();" in handle_pcm
    assert "bool vad_speech = res->vad_state == VAD_SPEECH;" in handle_pcm
    assert "sr_update_vad_rms_ema_locked(vad_speech);" in handle_pcm
    assert "s_sr.last_vad_speech_ms = now_ms;" in handle_pcm
    assert "int64_t vad_silence_ms = 0;" in handle_pcm
    assert "vad_silence_ms = now_ms - s_sr.last_vad_speech_ms;" in handle_pcm
    assert "bool vad_min_bridge" in handle_pcm
    assert "SR_SERVICE_VAD_MIN_BRIDGE_MS" in handle_pcm
    assert "bool vad_energy_bridge" in handle_pcm
    assert "s_sr.vad_rms_ema >= SR_SERVICE_VAD_RMS_STOP_THRESHOLD" in handle_pcm
    assert "SR_SERVICE_VAD_MAX_BRIDGE_MS" in handle_pcm
    assert "vad_speech || vad_min_bridge || vad_energy_bridge" in handle_pcm
    assert "sr_stream_write_locked(res->data, (size_t)res->data_size);" in handle_pcm

    vad_index = handle_pcm.index("bool vad_speech = res->vad_state == VAD_SPEECH;")
    write_index = handle_pcm.index("sr_stream_write_locked(res->data, (size_t)res->data_size);")
    assert vad_index < write_index


def main() -> int:
    result = "FAIL"
    reason = ""
    try:
        test_vad_silence_bridge_uses_rms_ema_with_time_bounds()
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
