#!/usr/bin/env python3
"""T06: AppSessionController is the sole App adapter for Session/SR/ringbuf."""

from __future__ import annotations

import pathlib
import sys


CASE_ID = "T06_APP_SESSION_CONTROLLER_BOUNDARY"
ROOT = pathlib.Path(__file__).resolve().parents[3]
APP = ROOT / "components" / "app_application"
CTRL_H = APP / "src" / "app_session_controller.h"
CTRL_C = APP / "src" / "app_session_controller.c"
CMAKE = APP / "CMakeLists.txt"


def require(condition: bool, reason: str) -> None:
    if not condition:
        raise AssertionError(reason)


def main() -> int:
    result = "FAIL"
    reason = ""
    try:
        require(CTRL_H.exists(), f"missing controller header: {CTRL_H}")
        require(CTRL_C.exists(), f"missing controller source: {CTRL_C}")

        header = CTRL_H.read_text(encoding="utf-8")
        source = CTRL_C.read_text(encoding="utf-8")
        cmake = CMAKE.read_text(encoding="utf-8")

        for token in (
            "app_session_controller_config_t",
            "app_session_event_cb_t",
            "APP_SESSION_EVENT_WAKE",
            "APP_SESSION_EVENT_UPDATED",
            "APP_SESSION_EVENT_ERROR",
            "app_session_controller_init",
            "app_session_controller_activate",
            "app_session_controller_start",
            "app_session_controller_stop",
            "app_session_controller_is_active",
            "app_session_controller_has_active_session",
            "app_session_controller_get_ai_model",
        ):
            require(token in header, f"missing controller API token: {token}")

        for forbidden in ("lvgl", "app_ui", "display_service"):
            require(forbidden not in header, f"controller header must not expose UI dependency: {forbidden}")
            require(forbidden not in source, f"controller source must not call UI/display: {forbidden}")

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
            require(token in source, f"controller source missing adapter token: {token}")

        require('"src/app_session_controller.c"' in cmake,
                "app_session_controller.c is not registered in CMake")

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
