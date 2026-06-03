#!/usr/bin/env python3
"""T07: SRService emits stable voice activity events without playback profile coupling."""

from __future__ import annotations

import pathlib
import re
import sys


CASE_ID = "T07_SR_VOICE_ACTIVITY_STATIC"
REPO_ROOT = pathlib.Path(__file__).resolve().parents[5]
SR_HEADER = REPO_ROOT / "components" / "service" / "include" / "sr_service.h"
SR_SOURCE = REPO_ROOT / "components" / "service" / "src" / "sr" / "sr_service.c"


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


def test_voice_activity_events_are_stable_and_single_profile() -> None:
    header = SR_HEADER.read_text(encoding="utf-8")
    source = SR_SOURCE.read_text(encoding="utf-8")
    voice_detect = extract_function(source, "sr_detect_voice_locked")
    reset_stream = extract_function(source, "sr_stream_reset_locked")
    reset_voice = extract_function(source, "sr_reset_voice_locked")

    assert "SR_SERVICE_EVENT_VOICE_ACTIVITY_START" in header
    assert "SR_SERVICE_EVENT_VOICE_ACTIVITY_END" in header
    assert "SR_SERVICE_VOICE_PROFILE_" not in header
    assert "sr_service_set_voice_profile" not in header
    assert "#define SR_SERVICE_VOICE_END_MS 500U" in source
    assert "PLAYBACK" not in source
    assert "int64_t rms_gate_candidate_ms;" in source
    assert "int64_t voice_last_ms;" in source
    assert "bool voice_activity_active;" in source
    assert "SR_SERVICE_VOICE_START_MS" not in source
    assert "SR_SERVICE_VOICE_END_MS" in voice_detect
    assert "sr_update_vad_rms_ema_locked(voice.vad_speech);" in voice_detect
    assert "sr_update_rms_gate_ema_locked();" in voice_detect
    assert "voice.rms_gate = s_sr.rms_gate_ema_q8 >=" in voice_detect
    assert "bool voice_qualified = voice.vad_speech || voice.rms_gate;" in voice_detect
    assert "bool rms_gate_ready = voice.rms_gate &&" in voice_detect
    assert "(uint32_t)(now_ms - s_sr.rms_gate_candidate_ms) >= SR_SERVICE_RMS_GATE_START_MS;" in voice_detect
    assert "bool voice_started = !s_sr.voice_activity_active &&" in voice_detect
    assert "(voice.vad_speech || rms_gate_ready);" in voice_detect
    assert "#define SR_SERVICE_RMS_GATE_EMA_WINDOW_MS 400U" in source
    assert "#define SR_SERVICE_RMS_GATE_EMA_ALPHA_NUM 8U" in source
    assert "#define SR_SERVICE_RMS_GATE_EMA_SCALE 256U" in source
    assert "#define SR_SERVICE_RMS_GATE_INPUT_CAP 32U" in source
    assert "#define SR_SERVICE_RMS_GATE_THRESHOLD 8U" in source
    assert "#define SR_SERVICE_RMS_GATE_START_MS 200U" in source
    assert "rms_voice" not in voice_detect
    assert "SR_SERVICE_VOICE_RMS_THRESHOLD" not in source
    assert "s_sr.vad_rms_ema >=" not in voice_detect
    assert "s_sr.rms >=" not in voice_detect
    assert "bool voice_qualified = voice.vad_speech &&" not in voice_detect
    assert "bool voice_qualified = voice.vad_speech || s_sr.rms >=" not in voice_detect
    assert "bool voice_qualified = voice.vad_speech || s_sr.vad_rms_ema >=" not in voice_detect
    assert "bool voice_qualified = voice.vad_speech ||" in voice_detect
    assert "bool voice_qualified = voice.vad_speech &&" not in voice_detect
    assert "sr_voice_rms_candidate_locked" not in source
    assert "s_sr.rms_gate_candidate_ms" in voice_detect
    assert "s_sr.voice_last_ms" in voice_detect
    assert "SR_SERVICE_EVENT_VOICE_ACTIVITY_START" in source
    assert "SR_SERVICE_EVENT_VOICE_ACTIVITY_END" in source
    assert "audio_service_is_output_active()" not in voice_detect
    assert "sr_stream_write_locked" not in voice_detect
    assert "sr_reset_voice_locked();" in reset_stream
    assert "s_sr.voice_activity_active = false;" in reset_voice
    assert "s_sr.rms_gate_candidate_ms = 0;" in reset_voice
    assert "s_sr.voice_last_ms = 0;" in reset_voice


def main() -> int:
    result = "FAIL"
    reason = ""
    try:
        test_voice_activity_events_are_stable_and_single_profile()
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
