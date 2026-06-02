#!/usr/bin/env python3
"""T26: Session JSON handling keeps the protocol flow visible."""

from __future__ import annotations

import pathlib
import re
import sys


CASE_ID = "T26_JSON_DISPATCH_READABILITY_STATIC"
ROOT = pathlib.Path(__file__).resolve().parents[5]
SESSION_C = ROOT / "components" / "service" / "src" / "session" / "session.c"


def require(condition: bool, reason: str) -> None:
    if not condition:
        raise AssertionError(reason)


def function_body(source: str, name: str) -> str:
    match = re.search(rf"static .*?\b{name}\([^)]*\)\s*\{{", source)
    require(match is not None, f"missing function {name}")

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


def main() -> int:
    result = "FAIL"
    reason = ""
    try:
        source = SESSION_C.read_text(encoding="utf-8")
        dispatch = function_body(source, "session_handle_json")

        require("switch (msg.type)" in dispatch, "session_handle_json must dispatch by protocol message type")
        for handler in (
            "session_handle_start_ack",
            "session_handle_turn_new",
            "session_handle_output_text",
            "session_handle_turn_done",
            "session_handle_close",
            "session_handle_error",
        ):
            require(f"static esp_err_t {handler}" in source, f"missing {handler}")
            require(f"return {handler}(&msg);" in dispatch, f"dispatch does not call {handler}")

        require("protocol_build_wake_start" not in dispatch,
                "wake_start construction must live in the start_ack handler")
        require("session_set_audio_publish_enabled(false)" not in dispatch,
                "audio publish policy must live in message handlers, not the dispatcher")
        require(dispatch.count("if (") <= 1,
                "session_handle_json should stay as parse + switch, not a long if chain")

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
