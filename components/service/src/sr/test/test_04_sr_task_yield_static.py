#!/usr/bin/env python3
"""T04: SRService long-running AFE tasks yield to avoid idle watchdog starvation."""

from __future__ import annotations

import pathlib
import re
import sys


CASE_ID = "T04_SR_TASK_YIELD_STATIC"
REPO_ROOT = pathlib.Path(__file__).resolve().parents[5]
SR_SERVICE_C = REPO_ROOT / "components" / "service" / "src" / "sr" / "sr_service.c"


def read_source() -> str:
    return SR_SERVICE_C.read_text(encoding="utf-8")


def extract_function(source: str, name: str) -> str:
    match = re.search(rf"static .*?\b{name}\([^)]*\)\s*\{{", source)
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


def test_sr_tasks_have_explicit_yield_points() -> None:
    source = read_source()
    feed_task = extract_function(source, "sr_feed_task")
    detect_task = extract_function(source, "sr_detect_task")

    assert "#define SR_SERVICE_TASK_YIELD_MS           10U" in source
    assert "vTaskDelay(pdMS_TO_TICKS(SR_SERVICE_TASK_YIELD_MS));" in feed_task
    assert "vTaskDelay(pdMS_TO_TICKS(SR_SERVICE_TASK_YIELD_MS));" in detect_task


def main() -> int:
    result = "FAIL"
    reason = ""
    try:
        test_sr_tasks_have_explicit_yield_points()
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
