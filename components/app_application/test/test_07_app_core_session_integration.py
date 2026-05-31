#!/usr/bin/env python3
"""T07: AppCore integrates Session through AppSessionController and AppEventBus."""

from __future__ import annotations

import pathlib
import sys


CASE_ID = "T07_APP_CORE_SESSION_INTEGRATION"
ROOT = pathlib.Path(__file__).resolve().parents[3]
APP = ROOT / "components" / "app_application"
EVENTS_H = APP / "include" / "app_events.h"
EVENT_BUS_C = APP / "src" / "app_event_bus.c"
CONFIG_H = APP / "include" / "app_config.h"
CORE_C = APP / "src" / "app_core.c"
FOOTER_C = APP / "src" / "app_ui" / "app_footer_bar.c"


def require(condition: bool, reason: str) -> None:
    if not condition:
        raise AssertionError(reason)


def main() -> int:
    result = "FAIL"
    reason = ""
    try:
        events_h = EVENTS_H.read_text(encoding="utf-8")
        event_bus_c = EVENT_BUS_C.read_text(encoding="utf-8")
        config_h = CONFIG_H.read_text(encoding="utf-8")
        core_c = CORE_C.read_text(encoding="utf-8")
        footer_c = FOOTER_C.read_text(encoding="utf-8")

        for token in (
            "APP_EVENT_SR_WAKE_WORD",
            "APP_EVENT_SESSION_UPDATED",
            "APP_EVENT_SESSION_ERROR",
        ):
            require(token in events_h, f"missing AppEvent: {token}")
            require(token in event_bus_c, f"missing AppEvent string: {token}")
            require(token in core_c, f"AppCore does not dispatch: {token}")

        for token in (
            "APP_SESSION_ENABLED",
            "APP_SESSION_WEBSOCKET_URI",
            "APP_SESSION_CLIENT_ID",
        ):
            require(token in config_h, f"missing app session config macro: {token}")

        for token in (
            '#include "app_config.h"',
            '#include "app_session_controller.h"',
            "app_ai_model_t ai",
            "on_app_session_event",
            "app_session_controller_init",
            "handle_sr_wake_word_event",
            "handle_session_updated_event",
            "handle_session_error_event",
            "show_ai_wake_prompt",
            "update_footer_from_ai",
            "app_model_build_from_services_with_ai(&s_app.ai",
            "app_session_controller_is_active()",
            "app_session_controller_start()",
            "app_session_controller_stop()",
        ):
            require(token in core_c, f"AppCore missing Session integration token: {token}")

        require("BOOT long press: show wake prompt" in core_c,
                "BOOT long press must only show the wake prompt before WakeNet")
        require("BOOT long press: stop AI" in core_c,
                "BOOT long press must stop active AI session")
        require("请说：你好，小智" in core_c,
                "BOOT long press prompt must tell the user to say the wake word")
        require("等待网络连接" in core_c,
                "network-not-ready AI text must be user-facing")
        require("SR wake: start AI session" in core_c,
                "WakeNet event must be the boundary that starts Session")
        require("APP_FOOTER_MODE_AI_STATUS" in core_c, "AppCore must render AI status footer")
        require("APP_FOOTER_MODE_AI_REPLY" in core_c, "AppCore must render AI reply footer")
        require("APP_FOOTER_MODE_AI_ERROR" in core_c, "AppCore must render AI error footer")
        require('{"BOOT长按", "AI"' in footer_c, "Home Footer must expose BOOT long press AI entry")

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
