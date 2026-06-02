#!/usr/bin/env python3
"""T08: device-side TTS+SR echo upload smoke runner is wired as an isolated test."""

from __future__ import annotations

import pathlib
import sys


CASE_ID = "T08_SR_TTS_ECHO_UPLOAD_RUNNER_STATIC"
REPO_ROOT = pathlib.Path(__file__).resolve().parents[5]
TEST_HEADER = REPO_ROOT / "components" / "test" / "include" / "test.h"
APP_MAIN = REPO_ROOT / "main" / "app_main.c"
MAIN_CMAKE = REPO_ROOT / "main" / "CMakeLists.txt"
TEST_CMAKE = REPO_ROOT / "components" / "test" / "CMakeLists.txt"
SR_TEST = REPO_ROOT / "components" / "service" / "src" / "sr" / "test" / "test_sr_service.c"


def require(condition: bool, message: str) -> None:
    if not condition:
        raise AssertionError(message)


def test_runner_is_explicitly_gated_and_diagnostic() -> None:
    header = TEST_HEADER.read_text(encoding="utf-8")
    app_main = APP_MAIN.read_text(encoding="utf-8")
    main_cmake = MAIN_CMAKE.read_text(encoding="utf-8")
    test_cmake = TEST_CMAKE.read_text(encoding="utf-8")
    source = SR_TEST.read_text(encoding="utf-8")

    require("#define TEST_SR_TTS_ECHO_UPLOAD_ENABLED 0" in header, "macro is not default-off")
    require("void test_run_sr_tts_echo_upload(void);" in header, "runner prototype missing")
    require("test_run_sr_tts_echo_upload();" in app_main, "app_main does not call runner")
    require("TEST_SR_TTS_ECHO_UPLOAD_ENABLED" in main_cmake, "main CMake does not pass macro")
    require("TEST_SR_TTS_ECHO_UPLOAD_ENABLED" in test_cmake, "test CMake does not pass macro")
    require("TEST_SR_TTS_ECHO: START device_side_only=1" in source, "device-side marker missing")
    require("sr_service_test_feed_wake()" in source, "runner does not latch wake for device-side diagnostics")
    require("sr_service_set_audio_publish_enabled(true)" in source, "runner does not force SR audio publishing")
    require("tts_player_start(player)" in source, "runner does not start TTS player")
    require("TEST_SR_TTS_ECHO_BASELINE" in source, "baseline measurement missing")
    require("echo_upload_samples" in source, "diagnostic verdict missing")
    require("TEST_SR_TTS_ECHO_SAMPLE" in source, "per-sample diagnostics missing")
    require("TEST_SR_TTS_ECHO_VOLUME" in source, "volume override macro missing")
    require("TEST_SR_TTS_ECHO_VOLUME" in test_cmake, "test CMake does not pass volume override")
    require("test_sr_tts_echo_audio.inc" in source, "real audio_test2 fixture include missing")
    audio_inc = (SR_TEST.parent / "test_sr_tts_echo_audio.inc").read_text(encoding="utf-8")
    for fixture in ("audio_t2", "audio_weather1", "audio_t6"):
        require(fixture in audio_inc, f"{fixture} fixture missing")


def main() -> int:
    result = "FAIL"
    reason = ""
    try:
        test_runner_is_explicitly_gated_and_diagnostic()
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
