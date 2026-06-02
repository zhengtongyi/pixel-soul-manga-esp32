#!/usr/bin/env python3
"""T10: BOOT AI entry keeps pre-session state IDLE and exits with user_exit."""

from __future__ import annotations

import pathlib
import re
import sys


CASE_ID = "T10_BOOT_AI_IDLE_AND_USER_EXIT"
ROOT = pathlib.Path(__file__).resolve().parents[3]
APP = ROOT / "components" / "app_application"
CORE_C = APP / "src" / "app_core.c"
CTRL_C = APP / "src" / "app_session_controller.c"
BUTTON_C = ROOT / "components" / "service" / "src" / "button" / "button_service.c"


def require(condition: bool, reason: str) -> None:
    if not condition:
        raise AssertionError(reason)


def function_body(source: str, name: str) -> str:
    match = re.search(rf"\b(?:static\s+)?(?:void|esp_err_t)\s+{re.escape(name)}\s*\([^)]*\)\s*\{{",
                      source)
    if not match:
        raise AssertionError(f"missing function: {name}")

    start = match.end()
    depth = 1
    pos = start
    while pos < len(source) and depth:
        if source[pos] == "{":
            depth += 1
        elif source[pos] == "}":
            depth -= 1
        pos += 1
    if depth != 0:
        raise AssertionError(f"unterminated function: {name}")
    return source[start:pos - 1]


def main() -> int:
    result = "FAIL"
    reason = ""
    try:
        core = CORE_C.read_text(encoding="utf-8")
        ctrl = CTRL_C.read_text(encoding="utf-8")
        button = BUTTON_C.read_text(encoding="utf-8")
        ctrl_h = (APP / "src" / "app_session_controller.h").read_text(encoding="utf-8")

        require("APP_AI_WAIT_CONNECTING_TEXT" in core,
                "AppCore must expose a pre-session wait-connecting footer text")
        require("session_stop_with_reason(\"user_exit\")" in ctrl,
                "AppSessionController stop must close active sessions with user_exit")
        require("sr_config.start_active = false" in ctrl,
                "SR must start paused; BOOT long press is the AI activation boundary")
        require("app_session_controller_activate" in ctrl_h and "app_session_controller_activate" in ctrl,
                "AppSessionController must expose AI activation")
        require("app_session_controller_is_active" in ctrl_h and "app_session_controller_is_active" in ctrl,
                "AppSessionController must expose BOOT AI activation state")
        require("app_session_controller_has_active_session" in ctrl_h and "app_session_controller_has_active_session" in ctrl,
                "AppSessionController must expose protocol Session activity separately")
        require("sr_service_set_active(true)" in ctrl,
                "AI activation must resume SR listening")
        require("sr_service_set_active(false)" in ctrl,
                "AI stop must pause SR listening")
        require("reset_ai_runtime" in ctrl,
                "AppSessionController must centralize AI runtime cleanup")

        idle_status = function_body(core, "show_idle_ai_status")
        require("APP_AI_STATE_IDLE" in idle_status,
                "pre-session AI footer status must keep App AI state IDLE")
        require("s_app.ai.active = false" in idle_status,
                "pre-session AI footer status must not mark AI active")
        require("APP_FOOTER_MODE_AI_STATUS" in idle_status,
                "pre-session AI footer status may render an AI status footer")

        wake_prompt = function_body(core, "show_ai_wake_prompt")
        require("app_session_controller_activate()" in wake_prompt,
                "gateway-online wake prompt must activate SR before waiting for wake word")
        require("show_idle_ai_status(APP_AI_WAKE_PROMPT_TEXT)" in wake_prompt,
                "gateway-online wake prompt must still tell the user to say the wake word")
        require(wake_prompt.find("APP_AI_GATEWAY_ONLINE") < wake_prompt.find("app_session_controller_activate()"),
                "BOOT prompt must only activate SR after gateway is confirmed online")
        require("request_gateway_probe(true)" in wake_prompt,
                "BOOT prompt must trigger gateway probe when status is unknown/offline")
        require("APP_AI_CHECK_GATEWAY_TEXT" in wake_prompt,
                "BOOT prompt must show gateway checking text before probe completes")
        require("APP_AI_STATE_WAKE_PROMPT" not in wake_prompt,
                "BOOT long press prompt must no longer use a non-session WAKE_PROMPT state")

        sr_wake = function_body(core, "handle_sr_wake_word_event")
        require("show_idle_ai_status(APP_AI_WAIT_CONNECTING_TEXT)" in sr_wake,
                "Wake-to-connect phase must render WAIT CONNECTING in the footer")
        require("APP_AI_STATE_THINKING" not in sr_wake,
                "Wake-to-connect phase must not show THINKING before Session is created")
        require(sr_wake.find("show_idle_ai_status(APP_AI_WAIT_CONNECTING_TEXT)") < sr_wake.find("app_session_controller_start()"),
                "WAIT CONNECTING must be shown before starting Session transport")

        get_ai = function_body(ctrl, "app_session_controller_get_ai_model")
        require("s_session_ctrl.session_started && snap.state == SESSION_STATE_IDLE" not in get_ai,
                "Controller must not project pre-ack Session start as THINKING")
        require("out->active = snap.session_active || snap.state != SESSION_STATE_IDLE" in get_ai,
                "Controller AI model must treat pre-ack local start as inactive")

        boot = function_body(core, "handle_boot_button")
        require("app_session_controller_is_active()" in boot,
                "BOOT long press must use BOOT AI activation state")
        require("app_session_controller_has_active_session()" in boot,
                "BOOT long press must retain defensive protocol Session cleanup")
        require("ai_active=%d session_active=%d" in boot,
                "BOOT long press must log AI and Session active flags")

        boot_long = function_body(button, "boot_long_press_cb")
        require("BOOT long press cb" in boot_long,
                "button service must log BOOT long press callback arrival")

        reset_session = function_body(ctrl, "reset_session_runtime")
        require("set_output_ducking(false)" in reset_session,
                "Session runtime reset must restore ducking")
        require("s_session_ctrl.session_started = false" in reset_session,
                "Session runtime reset must clear local session_started")
        require("rb_reset(s_session_ctrl.audio_tx_ringbuf)" in reset_session,
                "Session runtime reset must clear TX ringbuf")
        require("rb_reset(s_session_ctrl.audio_rx_ringbuf)" in reset_session,
                "Session runtime reset must clear RX ringbuf")

        reset_ai = function_body(ctrl, "reset_ai_runtime")
        require("reset_session_runtime()" in reset_ai,
                "AI runtime reset must include Session runtime cleanup")
        require("s_session_ctrl.ai_active = false" in reset_ai,
                "runtime reset must clear AI activation")
        require("sr_service_set_active(false)" in reset_ai,
                "runtime reset must be able to pause SR")

        on_update = function_body(ctrl, "on_session_update")
        require("snap.state == SESSION_STATE_IDLE && !snap.session_active" in on_update,
                "Session terminal IDLE update must be detected")
        require("reset_ai_runtime(true)" in on_update,
                "Session terminal IDLE update must fully reset App AI/SR runtime")

        activate = function_body(ctrl, "app_session_controller_activate")
        require("reset_session_runtime()" in activate,
                "BOOT activation must clear stale local runtime before enabling SR")

        start = function_body(ctrl, "app_session_controller_start")
        require("reset_session_runtime()" in start,
                "Session start must clear stale ringbuf/duck state before transport start")
        require("reset_ai_runtime(false)" not in start,
                "Session start must preserve BOOT AI activation while opening transport")
        require("reset_ai_runtime(true)" in start,
                "Session start failure must fully reset AI/SR runtime")

        stop = function_body(ctrl, "app_session_controller_stop")
        require("session_stop_with_reason(\"user_exit\")" in stop,
                "BOOT user exit must still send user_exit")
        require("reset_ai_runtime(true)" in stop,
                "BOOT user exit must fully reset AI/SR runtime")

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
