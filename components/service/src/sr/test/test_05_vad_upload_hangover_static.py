#!/usr/bin/env python3
"""T05: SRService does not hide extra post-roll state in audio publish."""

from __future__ import annotations

import pathlib
import re
import sys


CASE_ID = "T05_SR_NO_AUDIO_PUBLISH_POST_ROLL_STATIC"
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


def test_audio_publish_has_no_internal_post_roll_gate() -> None:
    source = read_source()
    voice_detect = extract_function(source, "sr_detect_voice_locked")
    audio_publish = extract_function(source, "sr_publish_audio_locked")
    reset_stream = extract_function(source, "sr_stream_reset_locked")

    assert "#define SR_SERVICE_VAD_RMS_ATTACK_NUM 35U" in source
    assert "#define SR_SERVICE_VAD_RMS_RELEASE_NUM 8U" in source
    assert "#define SR_SERVICE_VAD_RMS_ALPHA_DEN 100U" in source
    assert "#define SR_SERVICE_RMS_GATE_EMA_WINDOW_MS 400U" in source
    assert "#define SR_SERVICE_RMS_GATE_EMA_ALPHA_NUM 8U" in source
    assert "#define SR_SERVICE_RMS_GATE_EMA_SCALE 256U" in source
    assert "#define SR_SERVICE_RMS_GATE_INPUT_CAP 32U" in source
    assert "#define SR_SERVICE_RMS_GATE_THRESHOLD 8U" in source
    assert "#define SR_SERVICE_RMS_GATE_START_MS 200U" in source
    assert "SR_SERVICE_POST_ROLL_MS" not in source
    assert "voice_post_roll" not in source
    assert "int64_t last_vad_speech_ms;" not in source
    assert "uint32_t vad_rms_ema;" in source
    assert "uint32_t rms_gate_ema_q8;" in source
    assert "s_sr.vad_rms_ema = 0;" in reset_stream
    assert "s_sr.rms_gate_ema_q8 = 0;" in reset_stream
    assert "voice.vad_speech = res->vad_state == VAD_SPEECH;" in voice_detect
    assert "sr_update_vad_rms_ema_locked(voice.vad_speech);" in voice_detect
    assert "sr_update_rms_gate_ema_locked();" in voice_detect
    assert "bool voice_qualified = voice.vad_speech || voice.rms_gate;" in voice_detect
    assert "SR_SERVICE_VAD_MAX_BRIDGE_MS" not in source
    assert "sr_stream_write_locked(res->data, (size_t)res->data_size);" in audio_publish
    assert "sr_stream_write_locked" not in voice_detect
    assert "voice_activity_active" not in audio_publish


def main() -> int:
    result = "FAIL"
    reason = ""
    try:
        test_audio_publish_has_no_internal_post_roll_gate()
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
