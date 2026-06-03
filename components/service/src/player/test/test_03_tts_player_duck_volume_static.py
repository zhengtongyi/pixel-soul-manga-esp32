#!/usr/bin/env python3
"""T03: TTSPlayer exposes safe runtime volume control for output ducking."""

from __future__ import annotations

import pathlib
import re
import sys


CASE_ID = "TTS_PLAYER_T03_DUCK_VOLUME_STATIC"
REPO_ROOT = pathlib.Path(__file__).resolve().parents[5]
TTS_HEADER = REPO_ROOT / "components" / "service" / "include" / "tts_player.h"
TTS_SOURCE = REPO_ROOT / "components" / "service" / "src" / "player" / "tts_player.c"


def extract_function(source: str, name: str) -> str:
    match = re.search(rf"esp_err_t\s+{name}\([^)]*\)\s*\{{", source)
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


def test_runtime_volume_control_restores_default_volume() -> None:
    header = TTS_HEADER.read_text(encoding="utf-8")
    source = TTS_SOURCE.read_text(encoding="utf-8")
    set_volume = extract_function(source, "tts_player_set_volume")
    resume = extract_function(source, "tts_player_resume")
    interrupt = extract_function(source, "tts_player_interrupt")
    stop = extract_function(source, "tts_player_stop")

    assert "esp_err_t tts_player_set_volume(tts_player_t *player, int volume);" in header
    assert "esp_err_t tts_player_resume(tts_player_t *player);" in header
    assert "audio_service_set_volume(player->output_token, volume)" in set_volume
    assert "ESP_ERR_INVALID_ARG" in set_volume
    assert "ESP_ERR_INVALID_STATE" in set_volume
    assert "!player->running" in set_volume
    assert "player->output_token == AUDIO_SERVICE_TOKEN_NONE" in set_volume
    assert "audio_service_try_set_volume" not in interrupt
    assert "audio_service_set_volume(player->output_token, 0)" not in interrupt
    assert "++player->interrupt_generation" in interrupt
    assert "rb_reset(player->config.audio_rx_ringbuf)" in interrupt
    assert "rb_unblock_reader(player->config.audio_rx_ringbuf)" in interrupt
    assert "read_generation != player->interrupt_generation" in source
    assert "interrupted" not in source
    assert "tts_player_set_volume(player, player->config.volume)" in resume
    assert "audio_service_set_volume(player->output_token, player->config.volume)" in stop
    assert "audio_service_stop_output(&player->output_token)" in stop


def main() -> int:
    result = "FAIL"
    reason = ""
    try:
        test_runtime_volume_control_restores_default_volume()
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
