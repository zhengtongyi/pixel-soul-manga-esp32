#!/usr/bin/env python3
"""T16: KEY single click locally interrupts AI SPEAKING before page actions."""

from __future__ import annotations

import pathlib
import re
import sys


CASE_ID = "T16_KEY_LOCAL_OUTPUT_INTERRUPT"
ROOT = pathlib.Path(__file__).resolve().parents[3]
APP = ROOT / "components" / "app_application"
CORE_C = APP / "src" / "app_core.c"
CTRL_C = APP / "src" / "app_session_controller.c"
CTRL_H = APP / "src" / "app_session_controller.h"
SESSION_H = ROOT / "components" / "service" / "include" / "session.h"


def require(condition: bool, reason: str) -> None:
    if not condition:
        raise AssertionError(reason)


def function_body(source: str, name: str) -> str:
    match = re.search(
        rf"\b(?:static\s+)?(?:void|esp_err_t|bool)\s+{re.escape(name)}\s*\([^)]*\)\s*\{{",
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
        core = CORE_C.read_text(encoding="utf-8")
        ctrl = CTRL_C.read_text(encoding="utf-8")
        ctrl_h = CTRL_H.read_text(encoding="utf-8")
        session_h = SESSION_H.read_text(encoding="utf-8")

        key = function_body(core, "handle_key_button")
        game = function_body(core, "handle_game_button")
        interrupt = function_body(ctrl, "app_session_controller_interrupt_output")

        require("esp_err_t session_interrupt_output_local(const char *reason);" in session_h,
                "Session must expose local output interrupt API")
        require("esp_err_t app_session_controller_interrupt_output(void);" in ctrl_h,
                "AppSessionController must expose KEY interrupt API")
        require("session_interrupt_output_local(\"key_click\")" in interrupt,
                "controller interrupt must tag the local interrupt as key_click")
        require("set_output_ducking(false)" in interrupt,
                "controller interrupt must restore duck/mute state")
        require("session_set_audio_publish_enabled(false)" in interrupt,
                "controller interrupt must close audio publish")

        require("BUTTON_ACTION_SINGLE_CLICK" in key,
                "KEY handler must branch on single click")
        require("app_session_controller_interrupt_output()" in key,
                "KEY single click must try local AI output interrupt")
        require(key.find("app_session_controller_interrupt_output()") < key.find("handle_game_button(action)"),
                "KEY AI interrupt must run before page/game business")
        require("return;" in key[key.find("app_session_controller_interrupt_output()"):key.find("handle_game_button(action)")],
                "successful KEY AI interrupt must not fall through into page/game business")
        require("BUTTON_ACTION_SINGLE_CLICK" in game and "s_app.game.merit_count++" in game,
                "non-SPEAKING KEY single click must keep existing Game scoring path")

        require("output_interrupt" not in ctrl and "turn_terminate" not in interrupt,
                "local KEY interrupt must not send protocol-level interrupt messages")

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
