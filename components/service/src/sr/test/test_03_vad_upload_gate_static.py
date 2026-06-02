#!/usr/bin/env python3
"""T03: SRService publishes PCM only after wake and Session authorization."""

from __future__ import annotations

import pathlib
import re
import sys


CASE_ID = "T03_SR_VAD_UPLOAD_GATE_STATIC"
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


def test_afe_vad_is_enabled_with_strict_thresholds() -> None:
    source = read_source()

    assert "afe_cfg->vad_init = true;" in source
    assert "#define TEST_SR_VAD_MODE VAD_MODE_0" in source
    assert "#define SR_SERVICE_VAD_MODE TEST_SR_VAD_MODE" in source
    assert "#define SR_SERVICE_VAD_MODE_NAME SR_SERVICE_STRINGIFY(SR_SERVICE_VAD_MODE)" in source
    assert "afe_cfg->vad_mode = SR_SERVICE_VAD_MODE;" in source
    assert "esp_srmodel_filter(s_sr.models, ESP_VADN_PREFIX, NULL)" in source
    assert "afe_cfg->vad_model_name = vad_model_name;" in source
    assert '#define SR_SERVICE_VAD_BACKEND_NAME "VADNET1_MEDIUM"' in source
    assert '#define SR_SERVICE_VAD_BACKEND_NAME "WEBRTC"' in source
    assert "afe_cfg->vad_min_speech_ms = SR_SERVICE_VAD_MIN_SPEECH_MS;" in source
    assert "afe_cfg->vad_min_noise_ms = SR_SERVICE_VAD_MIN_NOISE_MS;" in source
    assert "#define SR_SERVICE_VAD_MIN_SPEECH_MS 100" in source
    assert "#define SR_SERVICE_VAD_MIN_NOISE_MS 800" in source
    assert "afe_cfg->vad_init = false;" not in source


def test_audio_publish_requires_only_wake_and_authorization() -> None:
    source = read_source()
    voice_detect = extract_function(source, "sr_detect_voice_locked")
    audio_publish = extract_function(source, "sr_publish_audio_locked")

    assert "update_levels_locked(res->data, (size_t)res->data_size);" in voice_detect
    assert "s_sr.wake_latched" in audio_publish
    assert "s_sr.audio_publish_enabled" in audio_publish
    assert "res->vad_state == AFE_VAD_SPEECH" in voice_detect or "res->vad_state == VAD_SPEECH" in voice_detect
    assert "sr_stream_write_locked(res->data, (size_t)res->data_size);" in audio_publish
    assert "sr_stream_write_locked" not in voice_detect
    assert "voice_activity_active" not in audio_publish
    assert "voice_post_roll" not in audio_publish
    assert "publish_segment_active" not in audio_publish

    wake_index = audio_publish.index("s_sr.wake_latched")
    publish_index = audio_publish.index("s_sr.audio_publish_enabled")
    write_index = audio_publish.index("sr_stream_write_locked(res->data, (size_t)res->data_size);")
    assert wake_index < write_index
    assert publish_index < write_index


def test_audio_publish_toggle_does_not_clear_pending_pcm() -> None:
    source = read_source()
    function = extract_function(source, "sr_service_set_audio_publish_enabled")

    assert "s_sr.audio_publish_enabled = enabled;" in function
    assert "rb_reset" not in function, "publish authorization must not drop queued user PCM"


def main() -> int:
    result = "FAIL"
    reason = ""
    try:
        test_afe_vad_is_enabled_with_strict_thresholds()
        test_audio_publish_requires_only_wake_and_authorization()
        test_audio_publish_toggle_does_not_clear_pending_pcm()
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
