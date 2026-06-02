#!/usr/bin/env python3
"""T14: App delays reply text from local PCM backlog and polls it cheaply."""

from __future__ import annotations

import pathlib
import re
import sys


CASE_ID = "T14_SESSION_PLAYER_FOOTER_SYNC"
ROOT = pathlib.Path(__file__).resolve().parents[3]
CTRL_H = ROOT / "components" / "app_application" / "src" / "app_session_controller.h"
CTRL_C = ROOT / "components" / "app_application" / "src" / "app_session_controller.c"
CORE_C = ROOT / "components" / "app_application" / "src" / "app_core.c"


def require(condition: bool, reason: str) -> None:
    if not condition:
        raise AssertionError(reason)


def main() -> int:
    result = "FAIL"
    reason = ""
    try:
        ctrl_h = CTRL_H.read_text(encoding="utf-8")
        ctrl_c = CTRL_C.read_text(encoding="utf-8")
        core_c = CORE_C.read_text(encoding="utf-8")

        for token in (
            "#define APP_SESSION_OUTPUT_TEXT_QUEUE_LEN 8U",
            "#define APP_SESSION_PCM_BYTES_PER_MS       32U",
            "#define APP_SESSION_TEXT_DELAY_MARGIN_MS   120U",
            "#define APP_SESSION_TEXT_MIN_INTERVAL_MS   900U",
            "rb_bytes_filled(s_session_ctrl.audio_rx_ringbuf)",
            "queued_bytes / APP_SESSION_PCM_BYTES_PER_MS",
            "now_ms + backlog_ms + APP_SESSION_TEXT_DELAY_MARGIN_MS",
            "s_session_ctrl.last_text_due_ms + APP_SESSION_TEXT_MIN_INTERVAL_MS",
            "output_text_queue_drop_oldest()",
            "output_text_queue_clear()",
            "session_poll_output_state()",
        ):
            require(token in ctrl_c, f"missing delayed text queue token: {token}")

        require("bool app_session_controller_poll(void);" in ctrl_h,
                "controller must expose an idle poll hook")
        require(re.search(r"#define\s+APP_CORE_IDLE_POLL_MS\s+100U", core_c) is not None,
                "AppCore must poll local playback and footer timing every 100ms")
        require("app_session_controller_poll()" in core_c,
                "AppCore idle tick must advance delayed reply text")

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
