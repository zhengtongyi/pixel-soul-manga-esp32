#!/usr/bin/env python3
"""T10: SR voice activity detection can be paused without pausing WakeNet."""

from __future__ import annotations

import pathlib
import re
import sys


CASE_ID = "T10_SR_VOICE_ACTIVITY_ACTIVE_STATIC"
ROOT = pathlib.Path(__file__).resolve().parents[5]
HEADER = ROOT / "components" / "service" / "include" / "sr_service.h"
SOURCE = ROOT / "components" / "service" / "src" / "sr" / "sr_service.c"


def require(condition: bool, reason: str) -> None:
    if not condition:
        raise AssertionError(reason)


def function_body(source: str, name: str) -> str:
    match = re.search(
        rf"(?:static\s+)?(?:void|bool|esp_err_t|sr_detect_events_t)\s+{name}\s*\([^)]*\)\s*\{{",
        source,
    )
    require(match is not None, f"missing function {name}")
    start = match.end()
    depth = 1
    pos = start
    while pos < len(source) and depth:
        if source[pos] == "{":
            depth += 1
        elif source[pos] == "}":
            depth -= 1
        pos += 1
    require(depth == 0, f"unterminated function {name}")
    return source[start : pos - 1]


def main() -> int:
    result = "FAIL"
    reason = ""
    try:
        header = HEADER.read_text(encoding="utf-8")
        source = SOURCE.read_text(encoding="utf-8")
        setter = function_body(source, "sr_service_set_voice_activity_enabled")
        detect = function_body(source, "sr_detect_locked")
        reset_wake = function_body(source, "sr_reset_wake_locked")

        require("bool voice_activity_enabled;" in header,
                "SR snapshot must expose voice activity gate state")
        require("esp_err_t sr_service_set_voice_activity_enabled(bool enabled);" in header,
                "SR must expose a focused voice activity gate API")
        require("bool voice_activity_enabled;" in source,
                "SR runtime must store voice activity gate state")
        require("s_sr.audio_publish_enabled = false;" in setter,
                "disabling voice activity must close SR audio publish")
        require("sr_reset_voice_locked();" in setter,
                "disabling voice activity must clear active voice state")
        require("s_sr.voice_activity_enabled = false;" in reset_wake,
                "wake reset must disable voice activity until Session reopens it")
        require("if (!s_sr.voice_activity_enabled)" in detect,
                "detect pipeline must stop before voice detection when gate is disabled")
        require(detect.find("if (!s_sr.voice_activity_enabled)") <
                detect.find("sr_detect_voice_locked(res)"),
                "voice activity gate must run before voice detection")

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
