#!/usr/bin/env python3
"""T16: KEY press locally interrupts AI SPEAKING before page actions."""

from __future__ import annotations

import pathlib
import re
import sys


CASE_ID = "T16_KEY_LOCAL_OUTPUT_INTERRUPT"
ROOT = pathlib.Path(__file__).resolve().parents[3]
APP = ROOT / "components" / "app_application"
CORE_C = APP / "src" / "app_core.c"
CTRL_C = APP / "src" / "app_ai_runtime.c"
CTRL_H = APP / "src" / "app_ai_runtime.h"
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
        key_interrupt_action = function_body(core, "key_action_can_interrupt")
        game = function_body(core, "handle_game_button")
        interrupt = function_body(ctrl, "app_ai_runtime_interrupt_output")

        require("esp_err_t session_terminate_turn(const char *reason);" in session_h,
                "Session must expose turn terminate API")
        require("esp_err_t app_ai_runtime_interrupt_output(void);" in ctrl_h,
                "AppAIRuntime must expose KEY interrupt API")
        require("session_terminate_turn(\"key_click\")" in interrupt,
                "controller interrupt must terminate the active turn as key_click")
        require("set_output_ducking(false)" in interrupt,
                "controller interrupt must restore duck/mute state")
        require("session_set_audio_publish_enabled" not in interrupt,
                "controller interrupt must leave audio publish cleanup to Session")

        require("BUTTON_ACTION_PRESS_DOWN" in key_interrupt_action and
                "BUTTON_ACTION_SINGLE_CLICK" in key_interrupt_action and
                "BUTTON_ACTION_LONG_PRESS" in key_interrupt_action and
                "BUTTON_ACTION_LONG_HOLD" in key_interrupt_action,
                "KEY handler must try AI interrupt on press down, click, and press actions")
        require("key_action_can_interrupt(action)" in key,
                "KEY handler must use the interrupt action helper")
        require("app_ai_runtime_is_active() || app_ai_runtime_has_active_session()" in key,
                "KEY handler must distinguish AI mode from page mode")
        require("app_ai_runtime_interrupt_output()" in key,
                "KEY press must try local AI output interrupt")
        require(key.find("app_ai_runtime_interrupt_output()") < key.find("handle_game_button(action)"),
                "KEY AI interrupt must run before page/game business")
        require("return;" in key[key.find("app_ai_runtime_interrupt_output()"):key.find("handle_game_button(action)")],
                "successful KEY AI interrupt must not fall through into page/game business")
        ai_mode_block = key[key.find("if (ai_mode)") : key.find("if (action == BUTTON_ACTION_VERY_LONG_PRESS")]
        require("button_action_to_str(action)" in ai_mode_block and
                ai_mode_block.rfind("return;") > ai_mode_block.rfind("KEY action ignored in AI mode"),
                "AI mode KEY events must be consumed instead of falling through to page/game business")
        require("BUTTON_ACTION_SINGLE_CLICK" in game and "s_app.game.merit_count++" in game,
                "non-AI KEY single click must keep existing Game scoring path")
        require("BUTTON_ACTION_PRESS_DOWN" not in game,
                "KEY press down must be reserved for fast AI interrupt, not page/game business")

        require("output_interrupt" not in ctrl,
                "KEY interrupt must use turn_terminate naming, not output_interrupt")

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
