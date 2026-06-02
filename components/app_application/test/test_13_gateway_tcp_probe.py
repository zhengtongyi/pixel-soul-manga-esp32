#!/usr/bin/env python3
"""T13: Gateway health uses a TCP probe before BOOT activates SR."""

from __future__ import annotations

import pathlib
import re
import sys


CASE_ID = "T13_GATEWAY_TCP_PROBE"
ROOT = pathlib.Path(__file__).resolve().parents[3]
APP = ROOT / "components" / "app_application"
CTRL_H = APP / "src" / "app_session_controller.h"
CTRL_C = APP / "src" / "app_session_controller.c"
CORE_C = APP / "src" / "app_core.c"
EVENTS_H = APP / "include" / "app_events.h"
EVENT_BUS_C = APP / "src" / "app_event_bus.c"
VIEW_MODELS_H = APP / "include" / "app_view_models.h"


def require(condition: bool, reason: str) -> None:
    if not condition:
        raise AssertionError(reason)


def function_body(source: str, name: str) -> str:
    match = re.search(rf"\b(?:static\s+)?(?:void|esp_err_t|bool|int)\s+{re.escape(name)}\s*\([^)]*\)\s*\{{",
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
        ctrl_h = CTRL_H.read_text(encoding="utf-8")
        ctrl_c = CTRL_C.read_text(encoding="utf-8")
        core = CORE_C.read_text(encoding="utf-8")
        events = EVENTS_H.read_text(encoding="utf-8")
        event_bus = EVENT_BUS_C.read_text(encoding="utf-8")
        view_models = VIEW_MODELS_H.read_text(encoding="utf-8")

        require("APP_AI_GATEWAY_UNKNOWN" in view_models, "missing gateway status enum in AI view model")
        require("gateway_status" in view_models, "app_ai_model_t must carry gateway status")
        require("APP_SESSION_EVENT_GATEWAY_UPDATED" in ctrl_h, "missing gateway update controller event")
        require("app_session_controller_probe_gateway_async" in ctrl_h, "missing async gateway probe API")
        require("app_session_controller_get_gateway_status" in ctrl_h, "missing gateway status getter")
        require("APP_EVENT_GATEWAY_UPDATED" in events and "APP_EVENT_GATEWAY_UPDATED" in event_bus,
                "gateway update must be posted through App event bus")

        require("#define APP_SESSION_GATEWAY_PROBE_TIMEOUT_MS 800U" in ctrl_c,
                "TCP probe timeout must be 800ms")
        require("#include \"lwip/sockets.h\"" in ctrl_c,
                "gateway probe must use lwIP sockets")
        tcp_probe = function_body(ctrl_c, "probe_gateway_tcp")
        tcp_connect = function_body(ctrl_c, "connect_with_timeout")
        require("connect_with_timeout(addr, APP_SESSION_GATEWAY_PROBE_TIMEOUT_MS)" in tcp_probe,
                "gateway probe must call bounded TCP connect helper")
        require("connect(" in tcp_connect and "select(" in tcp_connect,
                "gateway probe must use TCP connect with select timeout")
        require("session_start(" not in tcp_probe and "protocol_build_session_start" not in tcp_probe,
                "gateway TCP probe must not create Session or send protocol frames")
        require("session_start(" not in tcp_connect and "protocol_build_session_start" not in tcp_connect,
                "gateway TCP connect helper must not create Session or send protocol frames")

        wake_prompt = function_body(core, "show_ai_wake_prompt")
        gateway_update = function_body(core, "handle_gateway_updated_event")
        request_probe = function_body(core, "request_gateway_probe")
        require("request_gateway_probe(true)" in wake_prompt,
                "BOOT long press must probe gateway before showing wake prompt")
        require("app_session_controller_activate()" not in request_probe,
                "gateway probe request must not activate SR directly")
        require("app_session_controller_get_gateway_status()" in gateway_update,
                "gateway update handler must read gateway status")
        require("APP_AI_GATEWAY_ONLINE" in gateway_update and "show_ai_wake_prompt()" in gateway_update,
                "gateway online after BOOT probe must show wake prompt")
        require("APP_AI_GATEWAY_OFFLINE" in gateway_update and "APP_AI_GATEWAY_OFFLINE_TEXT" in gateway_update,
                "gateway offline after BOOT probe must show offline status")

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
