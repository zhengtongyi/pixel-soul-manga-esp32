#!/usr/bin/env python3
"""T04: Old flow, navigation events, and page wrapper symbols are removed."""

from __future__ import annotations

import pathlib
import sys


CASE_ID = "T04_OLD_SYMBOLS_REMOVED"
ROOT = pathlib.Path(__file__).resolve().parents[3]
APP = ROOT / "components" / "app_application"
DOCS = ROOT / "docs"


def require(condition: bool, reason: str) -> None:
    if not condition:
        raise AssertionError(reason)


def old_token(*parts: str) -> str:
    return "".join(parts)


def main() -> int:
    result = "FAIL"
    reason = ""
    try:
        cmake = (APP / "CMakeLists.txt").read_text(encoding="utf-8")
        events_h = (APP / "include" / "app_events.h").read_text(encoding="utf-8")
        event_bus_c = (APP / "src" / "app_event_bus.c").read_text(encoding="utf-8")
        ui_c = (APP / "src" / "app_ui" / "app_ui.c").read_text(encoding="utf-8")
        ui_internal_h = (APP / "src" / "app_ui" / "app_ui_internal.h").read_text(encoding="utf-8")
        footer_c = (APP / "src" / "app_ui" / "app_footer_bar.c").read_text(encoding="utf-8")
        module_doc = (APP / "APP_APPLICATION_MODULE.md").read_text(encoding="utf-8")
        ui_spec = (DOCS / "UI_SPEC.md").read_text(encoding="utf-8")

        removed_files = (
            APP / "include" / "app_page_manager.h",
            APP / "src" / "app_page_manager.c",
            APP / "src" / "app_flow" / "app_data_flow.c",
            APP / "src" / "app_flow" / "app_data_flow.h",
            APP / "src" / "app_flow" / "app_game_flow.c",
            APP / "src" / "app_flow" / "app_game_flow.h",
            APP / "src" / "app_flow" / "app_input_policy.c",
            APP / "src" / "app_flow" / "app_input_policy.h",
            APP / "src" / "app_ui" / "home" / "app_home_event.c",
            APP / "src" / "app_ui" / "home" / "app_home_event.h",
            APP / "src" / "app_ui" / "info" / "app_info_event.c",
            APP / "src" / "app_ui" / "info" / "app_info_event.h",
            APP / "src" / "app_ui" / "game" / "app_game_event.c",
            APP / "src" / "app_ui" / "game" / "app_game_event.h",
        )
        for path in removed_files:
            require(not path.exists(), f"old file still exists: {path}")

        old_sources = (
            "src/app_page_manager.c",
            "src/app_flow/app_data_flow.c",
            "src/app_flow/app_game_flow.c",
            "src/app_flow/app_input_policy.c",
            "src/app_ui/home/app_home_event.c",
            "src/app_ui/info/app_info_event.c",
            "src/app_ui/game/app_game_event.c",
            '"src/app_flow"',
        )
        for token in old_sources:
            require(token not in cmake, f"old source/include still registered: {token}")

        for token in (
            old_token("APP_EVENT_NAV_", "NEXT_PAGE"),
            old_token("APP_EVENT_NAV_", "HOME"),
        ):
            require(token not in events_h, f"old event still in app_events.h: {token}")
            require(token not in event_bus_c, f"old event still in app_event_bus.c: {token}")

        ui_wrapper_prefix = old_token("app_ui_", "page_")
        require(ui_wrapper_prefix not in ui_c, "AppUI still calls page wrapper symbols")
        require(ui_wrapper_prefix not in ui_internal_h, "AppUI internal header still declares page wrapper symbols")

        direct_page_calls = (
            "app_home_page_render",
            "app_home_page_reset_refs",
            "app_game_page_render",
            "app_game_page_reset_refs",
            "app_game_page_update_model",
            "app_game_page_show_hit_feedback",
            "app_info_page_render",
        )
        for token in direct_page_calls:
            require(token in ui_c, f"AppUI missing direct page call: {token}")

        require('{"BOOT长按", "AI"' in footer_c, "Footer must expose BOOT long press AI entry")
        require("BOOT 长按只激活 Footer 待唤醒提示" in module_doc,
                "module doc must state BOOT long press only shows wake prompt")
        require("SR wake 才正式启动 AI Session" in module_doc,
                "module doc must state SR wake starts AI Session")

        for token in (
            old_token("app_", "page_manager_"),
            old_token("app_", "input_policy_"),
            old_token("app_", "game_flow_"),
            old_token("app_", "data_flow_"),
        ):
            require(token not in module_doc, f"module doc still references old symbol: {token}")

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
