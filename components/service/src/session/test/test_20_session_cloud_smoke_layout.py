#!/usr/bin/env python3
"""T20: Session-only cloud smoke has a real-gateway runner layout."""

from __future__ import annotations

import pathlib
import sys


CASE_ID = "T20_SESSION_CLOUD_SMOKE_LAYOUT"
ROOT = pathlib.Path(__file__).resolve().parents[5]
RUNNER = ROOT / "components" / "service" / "src" / "session" / "test" / "smoke" / "test_session_cloud_smoke.c"
WEATHER1_INC = ROOT / "components" / "service" / "src" / "session" / "test" / "smoke" / "session_cloud_weather1_16k.raw.inc"
WEATHER2_INC = ROOT / "components" / "service" / "src" / "session" / "test" / "smoke" / "session_cloud_weather2_16k.raw.inc"
NOISE_INC = ROOT / "components" / "service" / "src" / "session" / "test" / "smoke" / "session_cloud_noise_16k.raw.inc"
LONG_STORY_INC = ROOT / "components" / "service" / "src" / "session" / "test" / "smoke" / "session_cloud_long_story_16k.raw.inc"
INTERRUPT_INC = ROOT / "components" / "service" / "src" / "session" / "test" / "smoke" / "session_cloud_interrupt_16k.raw.inc"
STOP_INC = ROOT / "components" / "service" / "src" / "session" / "test" / "smoke" / "session_cloud_stop_16k.raw.inc"
README = ROOT / "components" / "service" / "src" / "session" / "test" / "smoke" / "README.md"
TEST_H = ROOT / "components" / "test" / "include" / "test.h"
APP_MAIN = ROOT / "main" / "app_main.c"
MAIN_CMAKE = ROOT / "main" / "CMakeLists.txt"
TEST_CMAKE = ROOT / "components" / "test" / "CMakeLists.txt"
SERVICE_CMAKE = ROOT / "components" / "service" / "CMakeLists.txt"
ADAPTERS = ROOT / "components" / "service" / "src" / "session" / "session_adapters.c"


def require(condition: bool, reason: str) -> None:
    if not condition:
        raise AssertionError(reason)


def main() -> int:
    result = "FAIL"
    reason = ""
    try:
        require(RUNNER.exists(), f"missing cloud smoke runner: {RUNNER}")
        require(WEATHER1_INC.exists(), f"missing cloud smoke weather1 include: {WEATHER1_INC}")
        require(WEATHER2_INC.exists(), f"missing cloud smoke weather2 include: {WEATHER2_INC}")
        require(NOISE_INC.exists(), f"missing cloud smoke noise include: {NOISE_INC}")
        require(LONG_STORY_INC.exists(), f"missing cloud smoke long-story include: {LONG_STORY_INC}")
        require(INTERRUPT_INC.exists(), f"missing cloud smoke interrupt include: {INTERRUPT_INC}")
        require(STOP_INC.exists(), f"missing cloud smoke stop include: {STOP_INC}")
        require(README.exists(), f"missing smoke README: {README}")

        runner = RUNNER.read_text(encoding="utf-8")
        readme = README.read_text(encoding="utf-8")
        test_h = TEST_H.read_text(encoding="utf-8")
        app_main = APP_MAIN.read_text(encoding="utf-8")
        main_cmake = MAIN_CMAKE.read_text(encoding="utf-8")
        test_cmake = TEST_CMAKE.read_text(encoding="utf-8")
        service_cmake = SERVICE_CMAKE.read_text(encoding="utf-8")
        adapters = ADAPTERS.read_text(encoding="utf-8")

        require("TEST_SESSION_CLOUD_SMOKE_ENABLED" in test_h, "missing cloud smoke macro in test.h")
        require("test_run_session_cloud_smoke" in test_h, "missing cloud smoke prototype in test.h")
        require("test_run_session_cloud_smoke();" in app_main, "app_main does not call cloud smoke runner")
        require("../service/src/session/test/smoke/test_session_cloud_smoke.c" in test_cmake,
                "cloud smoke runner is not registered in test CMake")
        require("TEST_SESSION_CLOUD_SMOKE_ENABLED" in main_cmake, "main CMake does not propagate cloud smoke macro")
        require("TEST_SESSION_CLOUD_SMOKE_ENABLED" in test_cmake, "test CMake does not propagate cloud smoke macro")
        require("TEST_SESSION_CLOUD_SMOKE_ENABLED" in service_cmake, "service CMake does not propagate cloud smoke macro")
        require("TEST_SESSION_CLOUD_SMOKE_URI" in test_cmake, "test CMake does not propagate cloud smoke URI")
        require("TEST_SESSION_CLOUD_SMOKE_SCENARIO" in test_cmake,
                "test CMake does not propagate cloud smoke scenario selector")
        require("TEST_SESSION_CLOUD_SMOKE_ENABLED" in adapters, "adapter test bypass does not include cloud smoke")
        require("SESSION_CLOUD_SMOKE" in runner, "runner does not emit SESSION_CLOUD_SMOKE logs")
        require("TEST_SESSION_CLOUD_SMOKE: PASS" in runner, "runner does not emit final PASS log")
        require("cloud_02_weather_multi_turn" in runner, "runner does not define the weather multi-turn scenario")
        require("cloud_03_output_replacement" in runner, "runner does not define the output replacement scenario")
        require("cloud_04_stop_exact_projection" in runner, "runner does not define the stop exact projection scenario")
        require("TEST_SESSION_CLOUD_SMOKE_SCENARIO" in runner, "runner does not expose scenario selector")
        require("session_cloud_weather1_16k_pcm" in runner, "runner does not use embedded weather1 PCM")
        require("session_cloud_weather2_16k_pcm" in runner, "runner does not use embedded weather2 PCM")
        require("session_cloud_noise_16k_pcm" in runner, "runner does not use embedded 16k noise")
        require("session_cloud_long_story_16k_pcm" in runner, "runner does not use embedded long-story PCM")
        require("session_cloud_interrupt_16k_pcm" in runner, "runner does not use embedded interrupt PCM")
        require("session_cloud_stop_16k_pcm" in runner, "runner does not use embedded stop PCM")
        require("fill_noise_pcm" not in runner, "runner still uses synthetic noise generator")
        require("WAKE_OUTPUT_SEEN" in runner, "runner does not observe wake output boundary before uploading PCM")
        require("since_output_ms" in runner, "runner does not count hard-mute guard from output boundary")
        require("wait_ready(" not in runner,
                "runner must not wait for post-wake LISTENING before observing wake output_text")
        require("static bool wake_guard_ready" in runner and
                "snap->state == SESSION_STATE_LISTENING" in runner and
                "!snap->output_context_active" in runner,
                "runner must wait for post-greeting input readiness")
        require('if (output_seen &&\n            snap.session_active && snap.wake_sent &&\n' in runner,
                "runner must not upload wake-guard noise before the wake output boundary")
        wake_guard = runner[runner.index("static bool wake_guard_ready"):
                            runner.index("static bool write_noise_chunk", runner.index("static bool wake_guard_ready"))]
        require("streaming_enabled" not in wake_guard,
                "cloud smoke input readiness must not depend on audio publish state")
        require("not_turn_id" in runner, "runner does not require uploaded-audio turn to differ from wake greeting turn")
        require("snapshot_session_matches" in runner, "runner does not assert all weather turns stay in one session")
        require("turn_id_reused" in runner, "runner does not reject reused weather turn_id")
        require("between_weather_turns" in runner, "runner does not keep sending noise between weather turns")
        require("wait_turn_new_after_silence" in runner,
                "runner must wait for cloud turn_new after a silence tail")
        require("write_noise_chunk_best_effort" in runner,
                "runner must keep output-guard noise best-effort during playback")
        require("NOISE_TX_SKIP" in runner, "runner does not log skipped best-effort noise writes")
        require("NOISE_TX" in runner, "runner does not send/log ambient noise while waiting")
        require("QUIET_TAIL" in runner, "runner does not use low-RMS quiet tail after speech audio")
        require("TEST_SESSION_CLOUD_SMOKE_QUIET_TAIL_RMS_MAX" in runner,
                "runner does not document the quiet-tail RMS ceiling")
        require("quiet_bytes" in runner, "runner does not log quiet tail bytes")
        require("blocked_test_window" in runner, "runner does not report short-output blocked test windows")
        require("stop_output_text_unexpected" in runner,
                "runner does not fail stop exact when output_text is observed")
        require("audio_test2" in readme and "audio_weather1.wav" in readme and "audio_weather2.wav" in readme,
                "README does not document cloud smoke weather audio sources")
        require("audio_long_story.wav" in readme and "audio_t2.wav" in readme and "audio_control1.wav" in readme,
                "README does not document replacement/stop audio sources")
        require("TEST_SESSION_CLOUD_SMOKE_SCENARIO=3" in readme and
                "TEST_SESSION_CLOUD_SMOKE_SCENARIO=4" in readme,
                "README does not document cloud smoke scenario selection")
        require("audio_brownian_noise.wav" in readme, "README does not document cloud smoke noise source")
        require("-30dB" in readme, "README does not document attenuated ambient noise")

        forbidden = ("BOOT", "WakeNet", "UI")
        for word in forbidden:
            require(f"requires {word}" not in runner and f"requires {word}" not in readme,
                    f"cloud smoke must not require {word}")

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
