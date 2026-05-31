#!/usr/bin/env python3
"""T01: Session exposes the single business state model and starts IDLE."""

from __future__ import annotations

import pathlib
import re
import sys


CASE_ID = "T01_SESSION_INITIAL_STATE"
ROOT = pathlib.Path(__file__).resolve().parents[5]
HEADER = ROOT / "components" / "service" / "include" / "session.h"
SOURCE = ROOT / "components" / "service" / "src" / "session" / "session.c"
CMAKE = ROOT / "components" / "service" / "CMakeLists.txt"
EXPECTED_STATES = [
    "SESSION_STATE_IDLE",
    "SESSION_STATE_LISTENING",
    "SESSION_STATE_THINKING",
    "SESSION_STATE_SPEAKING",
    "SESSION_STATE_ERROR",
]


def require(condition: bool, reason: str) -> None:
    if not condition:
        raise AssertionError(reason)


def main() -> int:
    result = "FAIL"
    reason = ""
    try:
        require(HEADER.exists(), f"missing public header: {HEADER}")
        require(SOURCE.exists(), f"missing implementation: {SOURCE}")

        header = HEADER.read_text(encoding="utf-8")
        source = SOURCE.read_text(encoding="utf-8")
        cmake = CMAKE.read_text(encoding="utf-8")

        for state in EXPECTED_STATES:
            require(state in header, f"missing state in session.h: {state}")

        enum_body_match = re.search(r"typedef\s+enum\s*\{(?P<body>.*?)\}\s*session_state_t\s*;", header, re.S)
        require(enum_body_match is not None, "missing session_state_t enum")
        enum_body = enum_body_match.group("body")
        positions = [enum_body.find(state) for state in EXPECTED_STATES]
        require(all(pos >= 0 for pos in positions), "not all expected states are in session_state_t")
        require(positions == sorted(positions), "session states are not in the required order")

        require("session_snapshot_t" in header, "missing session_snapshot_t")
        require("session_get_snapshot" in header, "missing session_get_snapshot API")
        require("SESSION_STATE_IDLE" in source, "implementation does not initialize/report IDLE")
        require('"src/session/session.c"' in cmake, "session.c is not registered in service CMakeLists.txt")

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
