#!/usr/bin/env python3
"""T25: Backlog sampling must not emit a Session update every worker poll."""

from __future__ import annotations

import pathlib
import re
import sys


CASE_ID = "T25_BACKLOG_POLL_CALLBACK_STATIC"
ROOT = pathlib.Path(__file__).resolve().parents[5]
SESSION_C = ROOT / "components" / "service" / "src" / "session" / "session.c"


def require(condition: bool, reason: str) -> None:
    if not condition:
        raise AssertionError(reason)


def function_body(source: str, name: str) -> str:
    match = re.search(
        rf"(?:static\s+)?(?:void|bool|esp_err_t)\s+{name}\s*\([^)]*\)\s*\{{",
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
        source = SESSION_C.read_text(encoding="utf-8")
        sync_output = function_body(source, "session_sync_output")
        require(
            re.search(
                r"bool\s+notify_changed\s*=\s*"
                r"s_session\.output_playback_active\s*!=\s*output\.playback_active\s*;",
                source,
            )
            is not None,
            "Session output poll must notify only when playback activity changes",
        )
        require(
            "s_session.output_backlog_ms != output.backlog_ms" not in source,
            "raw backlog byte changes must not flood Session update callbacks",
        )
        require(
            "session_read_voice_activity_active" not in source,
            "Session output poll must not query SR voice activity state",
        )
        require(
            "session_set_audio_publish_enabled(true)" not in sync_output,
            "playback drain must not keep audio publish open; SR voice activity owns publish timing",
        )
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
