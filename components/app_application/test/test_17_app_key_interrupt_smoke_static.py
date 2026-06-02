#!/usr/bin/env python3
"""T17: normal App smoke firmware can inject a KEY click during SPEAKING."""

from __future__ import annotations

import pathlib
import sys


CASE_ID = "T17_APP_KEY_INTERRUPT_SMOKE_STATIC"
ROOT = pathlib.Path(__file__).resolve().parents[3]
APP = ROOT / "components" / "app_application"
CORE_C = APP / "src" / "app_core.c"
CMAKE = APP / "CMakeLists.txt"


def require(condition: bool, reason: str) -> None:
    if not condition:
        raise AssertionError(reason)


def main() -> int:
    result = "FAIL"
    reason = ""
    try:
        core = CORE_C.read_text(encoding="utf-8")
        cmake = CMAKE.read_text(encoding="utf-8")

        require("TEST_APP_KEY_INTERRUPT_SMOKE_ENABLED" in cmake,
                "app_application CMake must propagate the smoke macro")
        require("static void poll_key_interrupt_smoke(void)" in core,
                "AppCore must expose the private smoke poll hook")
        require(core.count("poll_key_interrupt_smoke();") >= 2,
                "AppCore must poll smoke state on idle and event paths")
        require(".id = BUTTON_ID_KEY" in core and
                ".action = BUTTON_ACTION_SINGLE_CLICK" in core,
                "smoke hook must post the real AppCore KEY single click event")
        require("snap.input_text[0] != '\\0'" in core,
                "smoke hook must skip empty-text wake greeting output")
        require("sr_service_test_feed_wake()" in core and
                "TEST_APP_KEY_INTERRUPT WAKE_LATCHED" in core,
                "smoke hook must latch SR wake before direct session_start")
        for marker in (
            "TEST_APP_KEY_INTERRUPT INPUT_READY",
            "TEST_APP_KEY_INTERRUPT SPEAKING",
            "TEST_APP_KEY_INTERRUPT INJECT_KEY",
            "TEST_APP_KEY_INTERRUPT PASS",
        ):
            require(marker in core, f"missing smoke marker: {marker}")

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
