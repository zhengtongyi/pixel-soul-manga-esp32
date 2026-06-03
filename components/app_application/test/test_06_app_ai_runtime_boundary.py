#!/usr/bin/env python3
"""T06: AppAIRuntime is the sole App adapter for Session/SR/ringbuf."""

from __future__ import annotations

import pathlib
import sys


CASE_ID = "T06_APP_AI_RUNTIME_BOUNDARY"
ROOT = pathlib.Path(__file__).resolve().parents[3]
APP = ROOT / "components" / "app_application"
CTRL_H = APP / "src" / "app_ai_runtime.h"
CTRL_C = APP / "src" / "app_ai_runtime.c"
CMAKE = APP / "CMakeLists.txt"


def require(condition: bool, reason: str) -> None:
    if not condition:
        raise AssertionError(reason)


def main() -> int:
    result = "FAIL"
    reason = ""
    try:
        require(CTRL_H.exists(), f"missing runtime header: {CTRL_H}")
        require(CTRL_C.exists(), f"missing runtime source: {CTRL_C}")

        header = CTRL_H.read_text(encoding="utf-8")
        source = CTRL_C.read_text(encoding="utf-8")
        cmake = CMAKE.read_text(encoding="utf-8")

        for token in (
            "app_ai_runtime_config_t",
            "app_ai_runtime_event_cb_t",
            "APP_AI_RUNTIME_EVENT_WAKE",
            "APP_AI_RUNTIME_EVENT_UPDATED",
            "APP_AI_RUNTIME_EVENT_ERROR",
            "app_ai_runtime_init",
            "app_ai_runtime_activate",
            "app_ai_runtime_start",
            "app_ai_runtime_stop",
            "app_ai_runtime_is_active",
            "app_ai_runtime_has_active_session",
            "app_ai_runtime_get_ai_model",
        ):
            require(token in header, f"missing runtime API token: {token}")

        for forbidden in ("lvgl", "app_ui", "display_service"):
            require(forbidden not in header, f"runtime header must not expose UI dependency: {forbidden}")
            require(forbidden not in source, f"runtime source must not call UI/display: {forbidden}")

        for token in (
            '#include "session.h"',
            '#include "sr_service.h"',
            '#include "ringbuf.h"',
            "rb_create(",
            "rb_destroy(",
            "rb_reset(",
            "session_start(",
            "session_stop_with_reason(",
            "session_get_snapshot(",
            "sr_service_start(",
            "sr_service_set_active(",
        ):
            require(token in source, f"runtime source missing adapter token: {token}")

        require('"src/app_ai_runtime.c"' in cmake,
                "app_ai_runtime.c is not registered in CMake")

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
