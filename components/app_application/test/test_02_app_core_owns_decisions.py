#!/usr/bin/env python3
"""T02: AppCore owns page, input, game, and data-flow decisions."""

from __future__ import annotations

import pathlib
import sys


CASE_ID = "T02_APP_CORE_OWNS_DECISIONS"
ROOT = pathlib.Path(__file__).resolve().parents[3]
APP = ROOT / "components" / "app_application"
CORE_C = APP / "src" / "app_core.c"


def require(condition: bool, reason: str) -> None:
    if not condition:
        raise AssertionError(reason)


def main() -> int:
    result = "FAIL"
    reason = ""
    try:
        source = CORE_C.read_text(encoding="utf-8")

        forbidden = (
            '#include "app_data_flow.h"',
            '#include "app_game_flow.h"',
            '#include "app_input_policy.h"',
            '#include "app_page_manager.h"',
            "app_" "data_flow_",
            "app_" "game_flow_",
            "app_" "input_policy_",
            "app_" "page_manager_",
            "APP_EVENT_NAV_" "NEXT_PAGE",
            "APP_EVENT_NAV_" "HOME",
        )
        for token in forbidden:
            require(token not in source, f"AppCore still delegates decision: {token}")

        required_state = (
            "app_state_t",
            "app_model_snapshot_t model",
            "app_game_model_t game",
            "app_footer_model_t footer",
            "app_page_t current_page",
        )
        for token in required_state:
            require(token in source, f"AppCore missing owned state: {token}")

        required_handlers = (
            "handle_boot_button",
            "handle_key_button",
            "handle_game_button",
            "handle_network_updated_event",
            "refresh_service_model",
            "render_current_page",
            "go_to_next_page",
        )
        for token in required_handlers:
            require(token in source, f"AppCore missing handler: {token}")

        required_side_effects = (
            "network_service_reset_credentials",
            "network_service_start_provisioning",
            "time_service_on_network_connected",
            "time_service_refresh_snapshot",
            "time_service_on_network_disconnected",
            "app_ui_render_frame",
            "app_ui_render_status",
            "app_ui_render_footer",
            "app_ui_update_game",
        )
        for token in required_side_effects:
            require(token in source, f"AppCore missing side effect: {token}")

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
