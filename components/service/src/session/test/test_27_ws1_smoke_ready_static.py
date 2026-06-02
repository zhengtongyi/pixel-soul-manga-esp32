#!/usr/bin/env python3
"""T27: WS1 smoke readiness follows Session input readiness, not upload state."""

from __future__ import annotations

import pathlib
import sys


CASE_ID = "T27_WS1_SMOKE_READY_STATIC"
ROOT = pathlib.Path(__file__).resolve().parents[5]
RUNNER = ROOT / "components" / "test" / "src" / "test_ws1_smoke.c"


def require(condition: bool, reason: str) -> None:
    if not condition:
        raise AssertionError(reason)


def extract_function(source: str, name: str) -> str:
    marker = f"static bool {name}"
    start = source.find(marker)
    require(start >= 0, f"missing function {name}")
    brace = source.find("{", start)
    require(brace >= 0, f"missing body for {name}")
    depth = 0
    for index in range(brace, len(source)):
        if source[index] == "{":
            depth += 1
        elif source[index] == "}":
            depth -= 1
            if depth == 0:
                return source[start:index + 1]
    raise AssertionError(f"unterminated function {name}")


def main() -> int:
    result = "FAIL"
    reason = ""
    try:
        source = RUNNER.read_text(encoding="utf-8")
        ready = extract_function(source, "ws1_smoke_ready_for_input")
        wait_ready = extract_function(source, "ws1_smoke_wait_ready")

        require("snap->state == SESSION_STATE_LISTENING" in ready,
                "input readiness must require LISTENING")
        require("snap->session_active" in ready, "input readiness must require active session")
        require("snap->wake_sent" in ready, "input readiness must require wake sent")
        require("!snap->output_context_active" in ready,
                "input readiness must require no active output")
        require("snap->session_id[0] != '\\0'" in ready,
                "input readiness must require session id")
        require("snap->last_error == ESP_OK" in ready,
                "input readiness must require healthy session")
        require("streaming_enabled" not in ready,
                "input readiness must not depend on audio publish state")

        require("ws1_smoke_ready_for_input(&snap)" in wait_ready,
                "wait_ready must use the input readiness helper")
        require("snap.streaming_enabled" not in wait_ready,
                "wait_ready must not require audio publish enabled")
        require("saw_output_context &&" in source and
                "ws1_smoke_ready_for_input(&snap)" in source,
                "INPUT_READY guard must use Session input readiness")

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
